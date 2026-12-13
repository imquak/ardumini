#ifndef SHELL_H
#define SHELL_H

#include <stdint.h>

uint8_t shell_tokenize(char *line, char **argv, uint8_t max_args);
void shell_redraw_prompt(void);
void shell_task(void);

#endif // SHELL_H
