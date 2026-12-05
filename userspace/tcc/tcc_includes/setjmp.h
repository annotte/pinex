#ifndef _SETJMP_H
#define _SETJMP_H
typedef unsigned long jmp_buf[8];
int  setjmp(jmp_buf buf);
void longjmp(jmp_buf buf, int val);
#endif
