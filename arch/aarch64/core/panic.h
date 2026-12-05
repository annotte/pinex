
#ifndef PANIC_H
#define PANIC_H
#include "../include/types.h"

void kpanic(const char* msg);
void kpanic_val(const char* msg, u64 val);
#define KPANIC(msg) kpanic("["  __FILE__ ":" "line] " msg)
#endif
