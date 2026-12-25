/* HELP (cmd/help.c). */
#ifndef INITECH_IBASE_HELP_H
#define INITECH_IBASE_HELP_H
#include "ibase/interp.h"
/* The help file's path, kept by the caller; HELP.DBS in the current
 * directory until set. */
void ibase_help_file(const char *path);
/* Show the HELP screens from the topic `name` names, or from the main menu
 * when it names none; back when the user leaves with Esc. */
void ibase_help(xb_interp *ip, const char *name);
/* The offer after a mistyped command: help on the command's verb. */
void ibase_help_command(xb_interp *ip, const char *line);
/* The text of the topic `name` for ASSIST's F1: its title and lines, each
 * ended by a NUL, *len bytes in all; the caller releases it. 0 without the
 * file or the topic. */
char *ibase_help_page(xb_interp *ip, const char *name, uint32_t *len);
int help_register(xb_interp *ip);
#endif
