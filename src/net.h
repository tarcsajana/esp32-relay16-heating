#pragma once

#include <stddef.h>

void netSetup();
void netLoop();
bool netOtaBusy();
bool netBoost();
void netPublishStatus(const char *json);
void netStatus(char *buf, size_t len);
const char *heatingStatus();
