#pragma once
#include "app/app.h"
int session_open(const char *root, const char *mode);
const OskAppFrame *session_step(OskInput in, int quick, float dt);
int session_exit(void);
void session_draw(float dt);
void session_close(void);

struct OskRaceMenu *session_character(void);
