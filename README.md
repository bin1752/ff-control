# ff-control

C sample/tool for controlling Force Feedback (FF) devices on Linux.

## Driver

- [berarma/new-lg4ff](https://github.com/berarma/new-lg4ff)

## Requirements

- Linux with evdev / force feedback support
- gcc
- Target event node (e.g., `/dev/input/event13`)

## Build & Run

```bash
gcc control.cpp -o control
sudo ./control /dev/input/event13
