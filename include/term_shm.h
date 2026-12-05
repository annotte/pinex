#ifndef TERM_SHM_H
#define TERM_SHM_H

/* Разделяемая память между /bin/gterm (процесс-эмулятор pty) и /bin/gui
 * (который рисует терминал внутри своего окна). gterm пишет сюда
 * символьную сетку терминала, gui читает и отрисовывает. */

#define TERM_SHM_ADDR 0x70000000ULL
#define TERM_SHM_COLS 200
#define TERM_SHM_ROWS 120

struct term_shm {
    int  active;                       /* gterm == 1, пока жив */
    int  cols;                        /* ширина клиентской области (символы) */
    int  rows;                        /* высота (символы) */
    int  cur_r;                       /* строка курсора */
    int  cur_c;                       /* колонка курсора */
    char screen[TERM_SHM_ROWS][TERM_SHM_COLS];
};

#endif /* TERM_SHM_H */
