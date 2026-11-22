#pragma once
#include "vmc.h"

void ui_begin();
void ui_draw(const vmc::View &v);
void ui_keyFlash(int key);  // 0=A 1=B 2=C
bool ui_screenshot(Print &out);
