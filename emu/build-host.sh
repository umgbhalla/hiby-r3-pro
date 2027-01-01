#!/bin/sh
set -e
cd "$(dirname "$0")"
cc -O2 -std=c11 $(sdl2-config --cflags) panel_sdl.c demo.c $(sdl2-config --libs) -o demo
echo built ./demo
