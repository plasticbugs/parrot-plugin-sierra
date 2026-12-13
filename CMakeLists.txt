# Sierra: Sierra's AGI and SCI adventure games, such as King's Quest and
# Space Quest, on the ColecoVision. Pick a game's VOL.0 (AGI) or
# RESOURCE.MAP (SCI) in the menu and press A: ScummVM's AGI or SCI engine
# (vendored from frank-quest, vendor/VENDORED.md) runs on the cart.
#
# The engines are more than SRAM holds, so this is a flash binary, run in
# place (XIP) from its slot (two slots when it's over 1 MB less 4K).
#
#   cmake -B build -G Ninja -DPICO_SDK_PATH=$HOME/pico-sdk
#   ninja -C build                     -> build/SIERRA.CVP
#
# and copy the .CVP into the card's /PLUGINS folder (docs/getting-started.md).
# tools/sim.sh runs it in the kit's simulator.
cmake_minimum_required(VERSION 3.13)
include(cmake/parrotcart.cmake)
project(sierra C CXX ASM)
parrotcart_init()

# The same source makes the same file, whenever and wherever it's built:
# __DATE__ and __TIME__ come from SOURCE_DATE_EPOCH, fixed here (2026-12-08).
set(BUILD_EPOCH 1796688000)
set(CMAKE_C_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})
set(CMAKE_CXX_COMPILER_LAUNCHER ${CMAKE_COMMAND} -E env SOURCE_DATE_EPOCH=${BUILD_EPOCH})

# the engines: vendor/frank-quest-sources.txt
set(V ${CMAKE_CURRENT_LIST_DIR}/vendor/frank-quest)
file(STRINGS ${CMAKE_CURRENT_LIST_DIR}/vendor/frank-quest-sources.txt lines)
set(ENGINE_SRC)
foreach(l ${lines})
  if(l MATCHES "^src/")
    list(APPEND ENGINE_SRC ${V}/${l})
  endif()
endforeach()
# vendored: its warnings aren't ours; -Os keeps it in its flash slots
set_source_files_properties(${ENGINE_SRC} PROPERTIES COMPILE_OPTIONS "-w;-Os")

add_executable(sierra src/cart.cpp src/sound.cpp src/saves.cpp src/stubs.cpp
               src/screen.c src/chip.c src/cardfs.c src/heap.c src/speechdac.c src/midiq.c
               ${CMAKE_CURRENT_LIST_DIR}/lib/tms9918/mirror.c ${CMAKE_CURRENT_LIST_DIR}/lib/tms9918/tms.c
               ${ENGINE_SRC})
set_source_files_properties(src/cart.cpp src/sound.cpp src/saves.cpp src/stubs.cpp
                            PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter;-Wno-missing-field-initializers")
# the picture's hot code at -O2 (screen.c puts its own in RAM)
set_source_files_properties(src/screen.c src/speechdac.c ${CMAKE_CURRENT_LIST_DIR}/lib/tms9918/mirror.c ${CMAKE_CURRENT_LIST_DIR}/lib/tms9918/tms.c
                            PROPERTIES COMPILE_OPTIONS "-O2")
# a list every TV frame (the frame kernel); while digital sound plays with a
# computer on the USB port, lists back to back (screen.c)
parrotcart_frames(sierra BACK_TO_BACK)
target_include_directories(sierra PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src)
target_include_directories(sierra SYSTEM PRIVATE ${CMAKE_CURRENT_LIST_DIR}/vendor/frank-quest/src
                           ${CMAKE_CURRENT_LIST_DIR}/vendor/frank-quest/src/engines)
# frank-quest's definitions (its CMakeLists.txt), AGI and SCI only, and the
# cart's changes to the engines (PARROTCART: vendor/VENDORED.md)
target_compile_definitions(sierra PRIVATE PARROTCART=1 __RP2350__=1 CABAL_HAVE_STDINT_H=1 ENABLE_AGI=1 ENABLE_SCI=1
  CABAL_LOW_MEMORY=1 DISABLE_GUI=1 DISABLE_DEFAULT_AUDIOCD_MANAGER=1 CABAL_MINIMAL_AUDIO=1
  CABAL_SCREEN_WIDTH=320 CABAL_SCREEN_HEIGHT=200 CABAL_VERSION="frank-quest-949301b"
  PICO_MALLOC_PANIC=0)
# The engine's error messages name their source file (__FILE__): as a path
# from here, so the build is the same wherever the repository is.
target_compile_options(sierra PRIVATE -fmacro-prefix-map=${CMAKE_CURRENT_LIST_DIR}/=)
# TinyUSB's interrupt handlers in SRAM: the engine runs from flash, and a
# handler there would wait on the XIP cache
target_compile_definitions(sierra PRIVATE PICO_RP2040_USB_FAST_IRQ=1)
# MIDI out: the messages wait in sound.cpp's queue (src/midiq.c) until each
# one's time, then go to cvusb's (CVUSB_MIDI_OUT_QUEUE), which a millisecond's
# worth fills. TinyUSB sends up to 256 bytes (64 USB-MIDI packets) each time
# its task runs, once a millisecond from cart.cpp's tick (64 bytes: 16).
target_compile_definitions(sierra PRIVATE CVUSB_MIDI_OUT_QUEUE=1024 CFG_TUD_MIDI_TX_EPSIZE=256)

# The features (docs/features.md): a USB keyboard, mouse and pads through a
# powered hub; MIDI out to a computer; the PSRAM (the engine's heap); the card.
cvcart_features(sierra PADS KEYBOARD MOUSE MIDI_OUT PSRAM CARD)

cvcart_plugin(sierra ID parrotcart.sierra NAME "Sierra" VERSION 0.2.2 BY "Parrot Cart"
              ICON src/icon.txt README README.md FILE SIERRA.CVP XIP
              HOME /Sierra OPENS .map .0 FILE_ICON src/file_icon.txt)
