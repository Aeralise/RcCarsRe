/* The slider files of the Settings folder: configuration variables of group 3 (src\core\settings.c). */
#ifndef SETTINGS_H
#define SETTINGS_H

int setGetInt(const char *section, const char *key, int *out);  /* 0x404770 with group 3 */
int setHasSection(const char *section);                         /* 0x404b90 with group 3 */
int setGetFloat(const char *section, const char *key, float *out);  /* 0x404950 with group 3 */
/* 0x487960: the value of a float slider (src\core\slider.c) */
float setSliderFloat(int min, int max, int value, float fmin, float fmax);
void setTerm(void);

#endif
