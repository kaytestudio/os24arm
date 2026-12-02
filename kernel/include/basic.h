#ifndef BASIC_H
#define BASIC_H

/*
 * The BASIC command's interpreter, a QuickBASIC 4.5-style dialect.
 *
 * Call basic_run() from the CLI or kernel_main.
 * Returns when the user types BYE, QUIT, SYSTEM, or EXIT.
 */

void basic_run(void);

#endif /* BASIC_H */

