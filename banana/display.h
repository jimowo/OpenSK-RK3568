#pragma once
#include <stdint.h>
enum { WIDTH = 640, HEIGHT = 480, SCANOUT_COUNT = 3 };
void display_track(double start);
int display_open(void);
int display_prime(int index, uint32_t *size);
int display_index(void);
const uint32_t *display_pixels(void);
int display_present(const uint32_t *rgba);
uint32_t *display_lower(int *pitch);
void display_close(void);
