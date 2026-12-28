# ff-control

C++ sample/tool for controlling Force Feedback (FF) devices on Linux.

## Driver

- [berarma/new-lg4ff](https://github.com/berarma/new-lg4ff)

## Requirements

- Linux with evdev / force feedback support
- `g++` (C++17 or later recommended)
- Target event node (e.g., `/dev/input/event13`)

## Build & Run

```bash
g++ -O2 -std=c++17 control.cpp -o control
sudo ./control /dev/input/event13
