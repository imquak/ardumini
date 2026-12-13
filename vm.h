#ifndef VM_H
#define VM_H

#include <stdint.h>
#include <stdbool.h>

bool vm_run_inline(const char *code, bool allow_ctrl_c);
bool vm_run_file(const char *filename, bool allow_ctrl_c);

#endif // VM_H
