/*
 * Measurements on the board.
 *
 * 1. Every operation of ML-KEM-512, 768 and 1024, RUNS times each, with the
 *    radio off and nothing else running:
 *
 *      time     the shortest and the average, in microseconds.
 *      stack    what a task that only runs that operation uses of its
 *               stack. The task gets a static stack filled with a known
 *               byte, and the bytes still untouched are counted afterwards.
 *               (The system's own figure is not used: Arduino-ESP32 2.0.x
 *               returns it truncated to 16 bits.)
 *      memory   with MLKEM_ESP32_ALLOC_STATS: the bytes the operation asks
 *               for, which must be exactly what mlkem-native declares in
 *               MLK_TOTAL_ALLOC_*; the largest single request; and the heap
 *               actually consumed, which includes the headers of the heap
 *               and cannot be less than what was asked for.
 *
 * 2. The times again with Wi-Fi on.
 *
 * 3. The cycles of the multiplications ML-KEM is made of, for operands of
 *    very different sizes. mlkem-native's defence against timing attacks
 *    assumes that a multiplication takes the same time whatever its
 *    operands. Six are measured, the bench_* functions below: 32 x 32 bits
 *    with a 32-bit and with a 64-bit result, 16 x 16 bits unsigned and
 *    signed, a sum of two signed 16 x 16 products, and the multiplication
 *    of two coefficients modulo q as mlkem-native writes it. What each one
 *    is made of depends on the chip and on the compiler, so it is read from
 *    the disassembly of the firmware, not from here: multiplications.py
 *    prints it, and checks that every multiplication instruction in the
 *    code of the library is one of those measured. This is a measurement on
 *    one chip with one compiler, not a proof.
 *
 * Lines that start with [PASS] or [FAIL] are checks; the rest are figures.
 * The verdict of the checks is repeated on the serial port (115200).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <Arduino.h>
#include <WiFi.h>
#include <bootloader_random.h>
#include <esp_idf_version.h>
#include <esp_timer.h>

#if ESP_IDF_VERSION_MAJOR >= 5
#include <esp_cpu.h>
#define cycleCount() esp_cpu_get_cycle_count()
#else
#include <hal/cpu_hal.h>
#define cycleCount() cpu_hal_get_cycle_count()
#endif

#include <MLKEM1024.h>
#include <MLKEM512.h>
#include <MLKEM768.h>

static const unsigned RUNS = 20;

/* The stack of the measuring task: room for what the library needs in each
 * build, with a wide margin. What is measured is how much of it is used. */
#if defined(MLKEM_ESP32_USE_STACK)
static const uint32_t TASK_STACK_BYTES = 48 * 1024;
#else
static const uint32_t TASK_STACK_BYTES = 16 * 1024;
#endif
static const uint8_t STACK_FILL = 0xA5; /* the byte FreeRTOS itself uses */

static StackType_t taskStack[TASK_STACK_BYTES];
static StaticTask_t taskBlock;
static SemaphoreHandle_t jobDone;

static int failures = 0;
static volatile bool finished = false;

static void check(bool ok, const char *what) {
  Serial.printf("[%s] %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) {
    failures++;
  }
}

/******************************* Operations ********************************/

enum Operation { NOTHING, KEYPAIR, ENCAPSULATE, DECAPSULATE };

static const char *const operationNames[] = {"empty task", "keypair",
                                             "encapsulate", "decapsulate"};

/* One parameter set: its sizes, its functions and the working memory
 * mlkem-native declares for each operation. */
struct Level {
  unsigned parameterSet;
  size_t pkBytes, skBytes, ctBytes;
  int (*keypair)(uint8_t *pk, uint8_t *sk);
  int (*encapsulate)(uint8_t *ct, uint8_t *ss, const uint8_t *pk, size_t pklen);
  int (*decapsulate)(uint8_t *ss, const uint8_t *ct, size_t ctlen,
                     const uint8_t *sk, size_t sklen);
  size_t declared[4]; /* by Operation */
};

template <typename Kem>
static Level levelOf(size_t keypair, size_t encapsulate, size_t decapsulate) {
  Level level = {Kem::PARAMETER_SET,
                 Kem::PUBLIC_KEY_SIZE,
                 Kem::SECRET_KEY_SIZE,
                 Kem::CIPHERTEXT_SIZE,
                 &Kem::generateKeypair,
                 &Kem::encapsulate,
                 &Kem::decapsulate,
                 {0, keypair, encapsulate, decapsulate}};
  return level;
}

static Level levels[3];

/* Keys, ciphertext and secrets of the level being measured. Static: the
 * stack figures are those of the library, not of these buffers. */
static uint8_t pk[MLKEM1024::PUBLIC_KEY_SIZE];
static uint8_t sk[MLKEM1024::SECRET_KEY_SIZE];
static uint8_t ct[MLKEM1024::CIPHERTEXT_SIZE];
static uint8_t ss1[MLKEM1024::SHARED_SECRET_SIZE];
static uint8_t ss2[MLKEM1024::SHARED_SECRET_SIZE];

/* A job for the measuring task, and what it found. */
struct Job {
  const Level *level;
  Operation operation;
  unsigned runs;
  bool ok;
  int64_t shortest, total; /* microseconds */
  size_t requestedMin, requestedMax, largest, heap;
};

static void perform(Job &job) {
  const Level &l = *job.level;
  job.ok = true;
  job.shortest = INT64_MAX;
  job.total = 0;
  job.requestedMin = SIZE_MAX;
  job.requestedMax = 0;
  job.largest = 0;
  job.heap = 0;
  for (unsigned run = 0; run < job.runs; run++) {
#if defined(MLKEM_ESP32_ALLOC_STATS)
    mlkem_esp32_alloc_stats_reset();
#endif
    int ret = 0;
    int64_t start = esp_timer_get_time();
    switch (job.operation) {
      case KEYPAIR:
        ret = l.keypair(pk, sk);
        break;
      case ENCAPSULATE:
        ret = l.encapsulate(ct, ss1, pk, l.pkBytes);
        break;
      case DECAPSULATE:
        ret = l.decapsulate(ss2, ct, l.ctBytes, sk, l.skBytes);
        break;
      default:
        break;
    }
    int64_t elapsed = esp_timer_get_time() - start;
    if (ret != 0 || (job.operation == DECAPSULATE &&
                     memcmp(ss1, ss2, sizeof(ss1)) != 0)) {
      job.ok = false;
    }
    job.total += elapsed;
    if (elapsed < job.shortest) {
      job.shortest = elapsed;
    }
#if defined(MLKEM_ESP32_ALLOC_STATS)
    size_t requested = mlkem_esp32_alloc_requested_peak();
    if (requested < job.requestedMin) {
      job.requestedMin = requested;
    }
    if (requested > job.requestedMax) {
      job.requestedMax = requested;
    }
    if (mlkem_esp32_alloc_largest_request() > job.largest) {
      job.largest = mlkem_esp32_alloc_largest_request();
    }
    if (mlkem_esp32_alloc_heap_peak() > job.heap) {
      job.heap = mlkem_esp32_alloc_heap_peak();
    }
#endif
    /* Let the idle task run between two operations. */
    delay(1);
  }
}

/***************************** Measuring task ******************************/

static void measuringTask(void *arg) {
  perform(*static_cast<Job *>(arg));
  xSemaphoreGive(jobDone);
  /* Wait here to be deleted: a task that deletes itself is cleaned up
   * later by the idle task, and its stack is about to be read and reused. */
  vTaskSuspend(NULL);
}

/* Run the job in a task of its own. Returns the bytes of stack the task
 * used, or 0 if it could not be created. */
static size_t runInTask(Job &job) {
  memset(taskStack, STACK_FILL, sizeof(taskStack));
  TaskHandle_t task = xTaskCreateStaticPinnedToCore(
      measuringTask, "mlkem-bench", TASK_STACK_BYTES, &job, 1, taskStack,
      &taskBlock, xPortGetCoreID());
  if (task == NULL) {
    job.ok = false;
    return 0;
  }
  xSemaphoreTake(jobDone, portMAX_DELAY);
  while (eTaskGetState(task) != eSuspended) {
    delay(1);
  }
  /* The stack grows down: what was never used is at the start. */
  size_t untouched = 0;
  while (untouched < sizeof(taskStack) && taskStack[untouched] == STACK_FILL) {
    untouched++;
  }
  vTaskDelete(task);
  return sizeof(taskStack) - untouched;
}

/******************************** Reports **********************************/

static void measure(const Level &level, Operation operation, bool withMemory) {
  Job job = {&level, operation, RUNS, false, 0, 0, 0, 0, 0, 0};
  size_t stack = runInTask(job);
  char name[48];
  snprintf(name, sizeof(name), "ML-KEM-%u %s", level.parameterSet,
           operationNames[operation]);

  Serial.printf("%s: time min %lld us, avg %lld us (%u runs); stack %u bytes\n",
                name, (long long)job.shortest, (long long)(job.total / RUNS),
                RUNS, (unsigned)stack);
  if (!job.ok) {
    Serial.printf("[FAIL] %s: the operation failed\n", name);
    failures++;
  }
  if (stack == 0 || stack >= TASK_STACK_BYTES) {
    Serial.printf("[FAIL] %s: the stack of the task was not measured\n", name);
    failures++;
  }
#if defined(MLKEM_ESP32_ALLOC_STATS)
  if (withMemory) {
    Serial.printf("%s: memory requested %u bytes, largest request %u, heap "
                  "consumed %u\n",
                  name, (unsigned)job.requestedMax, (unsigned)job.largest,
                  (unsigned)job.heap);
    char what[112];
#if !defined(MLK_CONFIG_SERIAL_FIPS202_ONLY)
    snprintf(what, sizeof(what),
             "%s: requests exactly the %u bytes mlkem-native declares", name,
             (unsigned)level.declared[operation]);
    check(job.requestedMin == level.declared[operation] &&
              job.requestedMax == level.declared[operation],
          what);
#endif
    snprintf(what, sizeof(what),
             "%s: the heap consumed is not less than the bytes requested",
             name);
    check(job.heap >= job.requestedMax, what);
  }
#else
  (void)withMemory;
#endif
}

static void measureAll(bool withMemory) {
  for (const Level &level : levels) {
    measure(level, KEYPAIR, withMemory);
    measure(level, ENCAPSULATE, withMemory);
    measure(level, DECAPSULATE, withMemory);
  }
}

/***************************** Multiplication ******************************/

extern "C" {
/* In RAM, so that the flash cache plays no part. Not inlined and called
 * through a pointer, so that every call is a multiplication made at run
 * time with the operands given. The 16-bit ones take their operands from
 * the low halves of a and b; the sum of two products, from both halves. */
uint32_t bench_mul32(uint32_t a, uint32_t b);
uint32_t bench_mul64(uint32_t a, uint32_t b);
uint32_t bench_mul16u(uint32_t a, uint32_t b);
uint32_t bench_mul16s(uint32_t a, uint32_t b);
uint32_t bench_mac16s(uint32_t a, uint32_t b);
uint32_t bench_fqmul(uint32_t a, uint32_t b);

/* 32 x 32 bits, the low 32 bits of the product. */
IRAM_ATTR __attribute__((noinline)) uint32_t bench_mul32(uint32_t a,
                                                         uint32_t b) {
  return a * b;
}

/* 32 x 32 bits, the whole 64-bit product: both halves are returned, mixed. */
IRAM_ATTR __attribute__((noinline)) uint32_t bench_mul64(uint32_t a,
                                                         uint32_t b) {
  uint64_t product = (uint64_t)a * b;
  return (uint32_t)product ^ (uint32_t)(product >> 32);
}

/* 16 x 16 bits, unsigned. */
IRAM_ATTR __attribute__((noinline)) uint32_t bench_mul16u(uint32_t a,
                                                          uint32_t b) {
  return (uint32_t)(uint16_t)a * (uint16_t)b;
}

/* 16 x 16 bits, signed: the product of two coefficients. */
IRAM_ATTR __attribute__((noinline)) uint32_t bench_mul16s(uint32_t a,
                                                          uint32_t b) {
  return (uint32_t)((int32_t)(int16_t)a * (int16_t)b);
}

/* The sum of two signed 16 x 16 products, as in the multiplication of two
 * polynomials: where the chip has a multiply-and-accumulate instruction,
 * this is where the compiler uses it. */
IRAM_ATTR __attribute__((noinline)) uint32_t bench_mac16s(uint32_t a,
                                                          uint32_t b) {
  int32_t sum = (int32_t)(int16_t)a * (int16_t)b;
  sum += (int32_t)(int16_t)(a >> 16) * (int16_t)(b >> 16);
  return (uint32_t)sum;
}

/* The multiplication of two coefficients modulo q = 3329, with the
 * arithmetic of mlkem-native (mlk_fqmul in src/mlkem-native/poly.c, which is
 * mlk_montgomery_reduce of src/mlkem-native/poly.h on a signed 16 x 16 product): the
 * operation the number-theoretic transform is made of. */
IRAM_ATTR __attribute__((noinline)) uint32_t bench_fqmul(uint32_t a,
                                                         uint32_t b) {
  int32_t product = (int32_t)(int16_t)a * (int16_t)b;
  uint16_t inverted = (uint16_t)((uint16_t)product * 62209u);
  int32_t reduced = product - (int32_t)(int16_t)inverted * 3329;
  return (uint32_t)(reduced >> 16);
}
}

typedef uint32_t (*Multiplication)(uint32_t, uint32_t);

static const unsigned MUL_CALLS = 1000;
static const unsigned MUL_RUNS = 50;
static portMUX_TYPE mulLock = portMUX_INITIALIZER_UNLOCKED;
static volatile Multiplication measured;
static volatile uint32_t sink;

/* Cycles of MUL_CALLS calls with interrupts off. */
static IRAM_ATTR uint32_t cyclesOf(uint32_t a, uint32_t b) {
  portENTER_CRITICAL(&mulLock);
  uint32_t start = cycleCount();
  for (unsigned i = 0; i < MUL_CALLS; i++) {
    sink = measured(a, b);
  }
  uint32_t cycles = cycleCount() - start;
  portEXIT_CRITICAL(&mulLock);
  return cycles;
}

static void measureMultiplication(const char *name, Multiplication function) {
  /* Operands of very different sizes, zeros and ones, the largest and the
   * most negative values of 16 and of 32 bits, and the constants ML-KEM
   * multiplies by (q = 3329 = 0x0d01 and its inverse modulo 2^16, 0xf301). */
  static const uint32_t operands[][2] = {
      {0x00000000, 0x00000000}, {0x00000001, 0x00000001},
      {0x00000003, 0x00000005}, {0x0000FFFF, 0x0000FFFF},
      {0x0000FFFF, 0xFFFF0000}, {0xFFFFFFFF, 0xFFFFFFFF},
      {0xFFFFFFFF, 0x00000001}, {0x00000001, 0xFFFFFFFF},
      {0x80000000, 0x80000000}, {0x12345678, 0x9ABCDEF0},
      {0x00000D01, 0x7FFFFFFF}, {0x0000F301, 0x0000FFFF},
      {0x00000000, 0xFFFFFFFF}, {0xAAAAAAAA, 0x55555555},
      {0x80008000, 0x80008000}, {0x7FFF7FFF, 0x7FFF7FFF},
      {0x0D010D01, 0xF301F301}, {0x7FFF8000, 0x80007FFF}};
  uint32_t lowest = UINT32_MAX, highest = 0;

  measured = function;
  cyclesOf(1, 1); /* once before measuring */
  for (const uint32_t *pair : operands) {
    uint32_t shortest = UINT32_MAX, longest = 0;
    for (unsigned run = 0; run < MUL_RUNS; run++) {
      uint32_t cycles = cyclesOf(pair[0], pair[1]);
      if (cycles < shortest) {
        shortest = cycles;
      }
      if (cycles > longest) {
        longest = cycles;
      }
    }
    Serial.printf("%s 0x%08lx, 0x%08lx: %lu to %lu cycles for %u calls "
                  "(%u runs)\n",
                  name, (unsigned long)pair[0], (unsigned long)pair[1],
                  (unsigned long)shortest, (unsigned long)longest, MUL_CALLS,
                  MUL_RUNS);
    if (shortest < lowest) {
      lowest = shortest;
    }
    if (shortest > highest) {
      highest = shortest;
    }
  }
  if (lowest == highest) {
    Serial.printf("%s: the same number of cycles for every pair of operands "
                  "(%lu for %u calls)\n",
                  name, (unsigned long)lowest, MUL_CALLS);
  } else {
    Serial.printf("%s: THE NUMBER OF CYCLES DEPENDS ON THE OPERANDS (%lu to "
                  "%lu for %u calls)\n",
                  name, (unsigned long)lowest, (unsigned long)highest,
                  MUL_CALLS);
  }
}

/********************************* Sketch **********************************/

static void printSummary() {
  Serial.printf("Results: %s\n",
                failures == 0 ? "ALL CHECKS PASSED" : "SOME CHECKS FAILED");
}

static void printBuild() {
  Serial.println();
  Serial.println("mlkem-esp32 measurements");
  Serial.printf("chip: %s revision %u, %u core%s, %u MHz\n", ESP.getChipModel(),
                (unsigned)ESP.getChipRevision(), (unsigned)portNUM_PROCESSORS,
                portNUM_PROCESSORS == 1 ? "" : "s",
                (unsigned)ESP.getCpuFreqMHz());
  Serial.printf("arduino-esp32 %d.%d.%d, ESP-IDF %s\n",
                ESP_ARDUINO_VERSION_MAJOR, ESP_ARDUINO_VERSION_MINOR,
                ESP_ARDUINO_VERSION_PATCH, ESP.getSdkVersion());
  Serial.printf("compiler: gcc %s, %s\n", __VERSION__,
#if defined(__OPTIMIZE_SIZE__)
                "optimized for size"
#elif defined(__OPTIMIZE__)
                "optimized for speed"
#else
                "not optimized"
#endif
  );
  Serial.printf("working memory: %s\n",
#if defined(MLKEM_ESP32_USE_STACK)
                "on the stack (MLKEM_ESP32_USE_STACK)"
#else
                "on the heap"
#endif
  );
  Serial.printf("Keccak: %s\n",
#if defined(MLK_CONFIG_SERIAL_FIPS202_ONLY)
                "one at a time (MLK_CONFIG_SERIAL_FIPS202_ONLY)"
#else
                "batched, as mlkem-native builds by default"
#endif
  );
}

void setup() {
  /* The radio is off for the first part: the hardware generator needs this
   * entropy source. */
  bootloader_random_enable();

  Serial.begin(115200);
  delay(1000);
  printBuild();

  levels[0] = levelOf<MLKEM512>(MLK_TOTAL_ALLOC_512_KEYPAIR,
                                MLK_TOTAL_ALLOC_512_ENCAPS,
                                MLK_TOTAL_ALLOC_512_DECAPS);
  levels[1] = levelOf<MLKEM768>(MLK_TOTAL_ALLOC_768_KEYPAIR,
                                MLK_TOTAL_ALLOC_768_ENCAPS,
                                MLK_TOTAL_ALLOC_768_DECAPS);
  levels[2] = levelOf<MLKEM1024>(MLK_TOTAL_ALLOC_1024_KEYPAIR,
                                 MLK_TOTAL_ALLOC_1024_ENCAPS,
                                 MLK_TOTAL_ALLOC_1024_DECAPS);

  jobDone = xSemaphoreCreateBinary();
  if (jobDone == NULL) {
    check(false, "the semaphore of the measuring task");
    bootloader_random_disable();
    printSummary();
    finished = true;
    return;
  }

  Serial.println();
  Serial.println("--- Radio off ---");
  Job nothing = {&levels[0], NOTHING, 1, false, 0, 0, 0, 0, 0, 0};
  Serial.printf("empty task: stack %u bytes\n", (unsigned)runInTask(nothing));
  measureAll(true);

  /* The entropy source must be off before Wi-Fi starts; from then on the
   * radio feeds the generator. */
  bootloader_random_disable();
  Serial.println();
  Serial.println("--- Wi-Fi on ---");
  if (WiFi.mode(WIFI_STA)) {
    delay(500);
    measureAll(false);
  } else {
    check(false, "Wi-Fi could not be started");
  }
  WiFi.mode(WIFI_OFF);

  Serial.println();
  Serial.println("--- Multiplications ---");
  measureMultiplication("mul32 (32 x 32 -> 32)", bench_mul32);
  measureMultiplication("mul64 (32 x 32 -> 64)", bench_mul64);
  measureMultiplication("mul16u (16 x 16 -> 32, unsigned)", bench_mul16u);
  measureMultiplication("mul16s (16 x 16 -> 32, signed)", bench_mul16s);
  measureMultiplication("mac16s (sum of two signed 16 x 16)", bench_mac16s);
  measureMultiplication("fqmul (two coefficients modulo q)", bench_fqmul);

  Serial.println();
  printSummary();
  finished = true;
}

void loop() {
  /* Repeat the verdict, so that it can be read whenever the monitor is
   * opened. */
  delay(5000);
  if (finished) {
    printSummary();
  }
}
