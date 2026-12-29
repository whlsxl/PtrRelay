#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build/native
c++ -std=c++17 -Wall -Wextra -Inative/core native/tests/tests.cpp native/core/hub.cpp $(pkg-config --cflags --libs libuv libusb-1.0) -o build/native/tests
build/native/tests
c++ -std=c++17 -DPTRRELAY_TEST_ADB -fPIC -shared native/core/hub.cpp $(pkg-config --cflags --libs libuv libusb-1.0) -o build/native/testhub.so
python3 native/tests/loopback.py build/native/testhub.so
