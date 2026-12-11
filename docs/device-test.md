# On-device test procedure

Run this on a real board before each release. The host tests and the
firmware builds of CI do not replace it: they cannot show that the code runs
within the stack and the flash of a device, how long it takes, or how long a
multiplication takes on its processor.

`docs/measurements.md` holds the results of the last run.

## What you need

- An ESP32 board on a USB port. The Xtensa chips (ESP32, ESP32-S3) and the
  RISC-V ones (ESP32-C3) are different processors, and what steps 3 and 4
  find on one says nothing about the other: run them on each chip that the
  release is to make a statement about.
- PlatformIO with the `espressif32` platform of the Arduino core to test,
  and arduino-cli with the same core, for step 6. The README says which
  versions of the core the library is built with; run the procedure with
  each.
- Python 3 with pyserial (`pip install pyserial`).
- The commit that will be released, with nothing else in the working tree.

The examples below are for an ESP32-S3 on `/dev/ttyACM0`. The test projects
have environments for three chips, named after a development board of each:
`esp32dev`, `esp32-s3-devkitc-1` and `esp32-c3-devkitm-1`. There is none for
the ESP32-P4, which the `espressif32` platform does not have: its run was
built with arduino-cli, as `docs/measurements.md` says under "Reproducing".

## The serial port of the board

Everything the tests say goes to `Serial` at 115200. Which port that is
depends on the board:

- A board with a USB-to-UART bridge, as most development boards have: nothing
  to do.
- A board whose only USB connector goes to the USB port of the chip itself
  (ESP32-S3, ESP32-C3; it shows up as USB device `303a:1001`): `Serial` has
  to be sent to that port. With PlatformIO, set this before the commands
  below; it is added to the flags of each project:

  ```sh
  export PLATFORMIO_BUILD_FLAGS="-DARDUINO_USB_MODE=1 -DARDUINO_USB_CDC_ON_BOOT=1"
  ```

  With arduino-cli, add the option to the name of the board:
  `esp32:esp32:esp32s3:CDCOnBoot=cdc`.

`test/serial_log.py` resets the board through the reset line of the port,
prints what it says and writes it to a file, until a line that matches
`--until`. It only records: read the verdict in the text.

## Steps

1. Note the board, the chip and its revision, the version of the Arduino
   core and the commit under test. esptool prints the chip and its revision
   when it connects, for instance with
   `esptool --port /dev/ttyACM0 flash-id`; the firmware of step 3 prints the
   chip, the core, ESP-IDF and the compiler.

2. **The three parameter sets, in one task and in two at once**
   (`test/build_variants`), with the working memory on the heap and on the
   stack.

   ```sh
   pio run -d test/build_variants -e esp32-s3-devkitc-1 -t upload
   python3 test/serial_log.py --port /dev/ttyACM0 --until '^Results:' \
     --log build_variants.txt
   pio run -d test/build_variants -e esp32-s3-devkitc-1-stack -t upload
   python3 test/serial_log.py --port /dev/ttyACM0 --until '^Results:' \
     --log build_variants-stack.txt
   ```

   Expected, both times: six `[PASS]` lines and `Results: ALL TESTS PASSED`.
   A task that is left with less than 2 KB of stack is a failure. Note the
   `never used` figures. Repeat the heap build with
   `-DMLKEM_ESP32_ALLOC_STATS` in the build flags to check that the shared
   allocation counter returns to zero after each run.

3. **Time, memory and multiplications** (`test/bench_device`), in its three
   builds: the default one, with Keccak one at a time, and with the working
   memory on the stack.

   ```sh
   for env in esp32-s3-devkitc-1 esp32-s3-devkitc-1-serial esp32-s3-devkitc-1-stack; do
     pio run -d test/bench_device -e $env -t upload
     python3 test/serial_log.py --port /dev/ttyACM0 --until '^Results:' \
       --log bench_device-$env.txt
   done
   ```

   Expected: `Results: ALL CHECKS PASSED`, after 18 `[PASS]` lines in the
   default build, 9 with Keccak one at a time and none with the working
   memory on the stack, where there is no heap to check. The checks are that
   each operation asks for exactly the bytes mlkem-native declares
   (`MLK_TOTAL_ALLOC_*`) and that the heap consumed is not less. The times,
   the stack and the heap consumed are figures: note them.

   The section `--- Multiplications ---` must say, for each of the six
   functions measured, `the same number of cycles for every pair of
   operands`. `THE NUMBER OF CYCLES DEPENDS ON THE OPERANDS` is a finding
   that the README has to report: mlkem-native's defence against timing
   attacks assumes it does not happen. Read the two figures on that line: a
   run is 1000 calls with the same operands, so a multiplication that takes
   one cycle more for some operands makes a difference of 1000 or more. A
   difference of a few cycles, which an ESP32-P4 gave with core 3.3.12, is
   something else, and is reported as that.

   What was measured is only known from the machine code. For the firmware
   that is on the board:

   ```sh
   build=test/bench_device/.pio/build/esp32-s3-devkitc-1
   python3 test/bench_device/multiplications.py \
     --objdump "$(find ~/.platformio/packages -name xtensa-esp32s3-elf-objdump | head -n 1)" \
     --firmware $build/firmware.elf \
     --library "$(find $build -name libmlkem-esp32.a)" > multiplications.txt
   ```

   The objdump is `xtensa-esp32-elf-objdump` for an ESP32 and
   `riscv32-esp-elf-objdump` for an ESP32-C3. Expected: a last line that
   starts with `COVERED`, which says that every multiplication instruction
   in the code of the library is in one of the functions measured, that
   there is no division besides the known ones on public values, and that
   the library calls no arithmetic routine of the compiler's runtime. `NOT
   COVERED` means the firmware has to measure something more before the
   result says anything about the library. Keep the report: it holds the
   disassembly of what was measured.

4. **Key storage on real flash** (`test/nvs_device`). It writes to the `nvs`
   partition of the board, in namespaces of its own.

   ```sh
   pio run -d test/nvs_device -e esp32-s3-devkitc-1 -t upload
   python3 test/nvs_device/reboots.py --port /dev/ttyACM0 --log nvs_device.txt
   ```

   The script first runs the test of the NVS functions, 23 checks, one of
   which fills NVS until a secret key does not fit. Then it resets the board
   100 times at random moments while the firmware replaces a seed record and
   a secret-key record of ML-KEM-1024 in turn, and after every reset each
   record must hold one of the two key pairs, whole. Expected: `PASSED`, and
   exit status 0. Status 2 means the run proved nothing, for instance
   because one of the two key pairs never showed up after a reset: repeat
   it.

   A run can also stop with `a save was refused while alternating`. That is
   a finding too: read the `nvs` partition before anything else
   (`esptool --port /dev/ttyACM0 read-flash 0x9000 0x5000 nvs.bin` with the
   default partition table), and see "Key storage in NVS" in
   `docs/measurements.md` for the two ways a record has been lost.

   This shows what resets do, not what power cuts do. What a reset does to
   the flash depends on the board: on the ESP32-P4 board measured it left
   the erase of a flash page unfinished, as a power cut would. Testing power
   cuts needs hardware that cuts the power of the board, and has not been
   done.

5. **This library and mldsa-esp32 in one firmware** (`test/coexist_mldsa`).

   ```sh
   pio run -d test/coexist_mldsa -e esp32-s3-devkitc-1 -t upload
   python3 test/serial_log.py --port /dev/ttyACM0 --until '^Results:' \
     --log coexist_mldsa.txt
   ```

   Expected: ten `[PASS]` lines and `Results: ALL TESTS PASSED`.

6. **The self-test of the package** (`examples/mlkem_test_vectors`), built
   from the ZIP as the Arduino IDE installs it, not from the repository.

   ```sh
   scripts/package.sh                      # writes dist/mlkem-esp32-<version>.zip
   export ARDUINO_DIRECTORIES_USER=$(mktemp -d)        # an empty sketchbook
   export ARDUINO_LIBRARY_ENABLE_UNSAFE_INSTALL=true   # allows --zip-path
   arduino-cli lib install --zip-path dist/mlkem-esp32-*.zip
   sketch=$ARDUINO_DIRECTORIES_USER/libraries/mlkem/examples/mlkem_test_vectors
   fqbn=esp32:esp32:esp32s3:CDCOnBoot=cdc

   arduino-cli compile --fqbn $fqbn --warnings all --build-path /tmp/vectors $sketch
   arduino-cli upload -p /dev/ttyACM0 --fqbn $fqbn --input-dir /tmp/vectors
   python3 test/serial_log.py --port /dev/ttyACM0 --until '^Results:' \
     --log mlkem_test_vectors.txt
   ```

   And again with the working memory on the stack, adding to the compile
   command:

   ```sh
     --build-property compiler.cpp.extra_flags=-DMLKEM_ESP32_USE_STACK \
     --build-property compiler.c.extra_flags=-DMLKEM_ESP32_USE_STACK
   ```

   Expected: `KAT: PASS` for each of the three parameter sets, with the
   SHA-256 that mlkem-native publishes in its `META.yml`
   (`test/upstream/META.yml` here); `NIST ACVP: PASS`, with 51 cases passed
   and none failed or omitted; `Default random source restored: PASS`;
   `Results: ALL TESTS PASSED`; and no warning in the build. The last line
   before the verdict gives the stack the test task never used: under 2 KB,
   the task of the example needs a larger stack.

   The other five examples can be run the same way. Each ends with a line
   that says whether it did what it describes.

7. Write the figures in `docs/measurements.md`. The files that
   `serial_log.py` and `reboots.py` wrote are not kept in the repository.

## Things that go wrong on the bench

- **Text missing from the serial output, Arduino core 2.0.x.** When `Serial`
  is the USB port of the chip, a task that runs on the other processor core
  than the sketch loses part of what it prints: characters are missing in
  the middle of lines. Flushing after each line does not cure it. The
  examples and the test firmware that print from a task of their own create
  it on the core the sketch runs on (`xTaskCreatePinnedToCore` with
  `xPortGetCoreID()`); keep that in new ones. It was not seen with cores
  3.3.12 and 4.0.0.
- **Text missing from the start.** What a board prints before the port is
  open on the PC is lost. `test/serial_log.py` opens the port first and then
  resets the board. With a serial monitor, the test firmware repeats its
  verdict every few seconds, but not its figures: reset the board with the
  monitor open.
- **The first start is not in the log.** Uploading restarts the board, so
  the firmware has already run once when `test/serial_log.py` resets it. It
  matters for `mlkem_nvs_storage`, which generates its key pair on the first
  start only. To record that start, erase the `nvs` partition without
  restarting the board, and then run `serial_log.py`; with the default
  partition table:
  `esptool --port /dev/ttyACM0 --after no-reset erase-region 0x9000 0x5000`.
- **The chip revision.** Core 2.0.x prints revision 0 for a chip that cores
  3.x and 4.x, and esptool, call revision 2 (v0.2). Take the revision from
  esptool.
- **Task watchdog reset.** A task that computes for more than about five
  seconds without yielding trips the task watchdog. The test task of
  `mlkem_test_vectors` yields between cases; keep that if you change it.
- **Wrong stack readings.** On Arduino core 2.0.x,
  `uxTaskGetStackHighWaterMark()` is truncated to 16 bits, so it wraps for a
  task with more than 64 KB of stack free. `test/bench_device` measures by
  filling a static stack and counting the bytes left untouched.
- **esptool cannot read the flash back.** With esptool 5.3 on an ESP32-S3
  through the USB port of the chip, `read-flash` stopped at the same block
  every time; `--no-stub` read it. Writing was not affected.
- **A full `nvs` partition.** Step 4 needs room for two records of
  ML-KEM-1024 and their replacements, and the examples that store a key
  leave it in NVS. On a board whose `nvs` partition another firmware has
  filled, erase the flash first (`esptool erase-flash`), if nothing on the
  board is worth keeping.
