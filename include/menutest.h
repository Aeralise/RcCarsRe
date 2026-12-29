/* Rebuild only: the menus' test commands (src\game\menutest.c), run by the developer console. */
#ifndef MENUTEST_H
#define MENUTEST_H

int menuTestCommand(int argc, char **argv);     /* 1 when the command was one of them: click, pick, garage */
void menuGarageTestLog(void);                   /* menugarage.c: the garage's state into the log */

#endif
