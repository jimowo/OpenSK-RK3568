#pragma once
#include "app/app.h"
void pad_open(void);
int pad_poll(OskInput *in, int *shortcut);
void pad_close(void);
void pad_panel(const OskAppFrame *f, double fps, int menu);

int pad_dirty(void);
