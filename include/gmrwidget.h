/* Interface widget classes of the menus (src\game\gmrbtn.c). */
#ifndef GMRWIDGET_H
#define GMRWIDGET_H

#include "gmp.h"
#include "font.h"
#include "csi.h"

#define GMR_BTN GMP_FOURCC('&', 'B', 'T', 'N')     /* GMR_Button */
#define GMR_HDR GMP_FOURCC('&', 'H', 'D', 'R')     /* GMR_Header */
#define GMR_STT GMP_FOURCC('&', 'S', 'T', 'T')     /* GMR_Static */
#define GMR_MBB GMP_FOURCC('&', 'M', 'B', 'B')     /* GMR_MsgBoxButton */
#define GMR_SHS GMP_FOURCC('&', 'S', 'H', 'S')     /* GMR_ShotList */
#define GMR_APV GMP_FOURCC('&', 'A', 'P', 'V')     /* GMR_AnimPreview */
#define GMR_PGS GMP_FOURCC('&', 'P', 'G', 'S')     /* GMR_Progress */
#define GMR_ENM GMP_FOURCC('&', 'E', 'N', 'M')     /* GMR_Enum */
#define GMR_SLD GMP_FOURCC('&', 'S', 'L', 'D')     /* GMR_Slider */
#define GMR_TBL GMP_FOURCC('&', 'T', 'B', 'L')     /* GMR_Table (0x2654424c) */

#define GMR_EDT GMP_FOURCC('&', 'E', 'D', 'T')     /* GMR_Edit (0x26454454) */
#define GMR_HKY GMP_FOURCC('&', 'H', 'K', 'Y')     /* GMR_HotKey (0x26484b59) */

/* gmrhotkey.c: GMR_HotKey */
struct INPBIND;
int gmrHotKeyProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);   /* 0x4b6900 */
int gmrHotKeySetup(GMPADDR *a, UINT_PTR title, FONT *font, float split1, float split2); /* 0x4b73d0 */
int gmrHotKeySet(GMPADDR *a, int col, const struct INPBIND *b);                      /* 0x4b7430 */
int gmrHotKeyGet(GMPADDR *a, int col, struct INPBIND *out);                          /* 0x4b7480 */
int gmrHotKeyColumn(GMPADDR *a);                                                      /* 0x4b74c0 */

/* gmrtable.c: GMR_Table */
typedef int (*GMRTBLCMP)(void *a, void *b, int param);  /* the rows' data and the sort's parameter */
typedef struct GMRTBLDRAW {         /* message 0x275 to the table's screen: a cell without text */
    void *data;                     /* the row's data */
    int row, col;
    float rect[4];
    int selected;
} GMRTBLDRAW;
int gmrTableProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);    /* 0x4bbd80 */
int gmrTableSetup(GMPADDR *a, GMPADDR *vsb, int cols, const float *widths, unsigned flags, unsigned flags2); /* 0x4bc200 */
int gmrTableAddScrollBar(GMPADDR *a, int id, float width);                            /* 0x4bc290 */
int gmrTableSetHeader(GMPADDR *a, float height, int p3);                              /* 0x4bc670 */
int gmrTableAddRow(GMPADDR *a, float height, void *data);                             /* 0x4bc5a0 */
int gmrTableSetCell(GMPADDR *a, int row, int col, FONT *font, unsigned fontFlags, unsigned color, unsigned flags,
                    UINT_PTR fmt, ...);                                                /* 0x4bc6d0 */
int gmrTableSetHeadCell(GMPADDR *a, int col, FONT *font, unsigned fontFlags, unsigned color, int unused,
                        UINT_PTR fmt, ...);                                            /* 0x4bc7d0 */
int gmrTableSetWidths(GMPADDR *a, const float *widths);                               /* 0x4bc470 */
int gmrTableSetHeadHeight(GMPADDR *a, float height);                                  /* 0x4bc4c0 */
int gmrTableSetRowHeights(GMPADDR *a, float height);                                  /* 0x4bc500 */
int gmrTableFindData(GMPADDR *a, const void *data);                                   /* 0x4bc8b0 */
int gmrTableSetFirst(GMPADDR *a, int first);                                          /* 0x4bca20 */
int gmrTableVisibleRows(GMPADDR *a);                                                  /* 0x4bca80 */
int gmrTableGetSelected(GMPADDR *a);                                                  /* 0x4bc8f0 */
void *gmrTableGetSelectedData(GMPADDR *a);                                            /* 0x4bc920 */
void *gmrTableGetData(GMPADDR *a, int row);                                           /* 0x4bc960 */
int gmrTableSelect(GMPADDR *a, int row);                                              /* 0x4bc9a0 */
int gmrTableRowCount(GMPADDR *a);                                                     /* 0x4bcb00 */
int gmrTableSort(GMPADDR *a, GMRTBLCMP cmp, int param);                               /* 0x4bcb60 */
int gmrTableRemoveRow(GMPADDR *a, int row);                                           /* 0x4bcc10 */
int gmrTableClear(GMPADDR *a);                                                        /* 0x4bccf0 */
/* raceresults.c: the results page's table (its rows kept there) */
int resultsTableOwns(GMPADDR *a);
int resultsTableProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);

/* gmredit.c: GMR_Edit */
int gmrEditProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);     /* 0x4b3650 */
int gmrEditSetup(GMPADDR *a, const char *title, FONT *font, float split, int mark, unsigned align); /* 0x4b41e0 */
int gmrEditSetMax(GMPADDR *a, int n);                                                 /* 0x4b43f0 */
int gmrEditSetForbidden(GMPADDR *a, const char *chars);                               /* 0x4b4380 */
int gmrEditSetAlign(GMPADDR *a, unsigned align);                                      /* 0x4b4290 */
UINT_PTR gmrEditSetEmpty(GMPADDR *a, UINT_PTR text);                                  /* 0x4b4330 */
int gmrEditSetSlide(GMPADDR *a, unsigned flags);                                      /* 0x4b44c0 */
int gmrEditSetSplit(GMPADDR *a, float split);                                         /* 0x4b4240 */
int gmrEditSetGap(GMPADDR *a, float gap);                                             /* 0x4b4430 */
int gmrEditSetText(GMPADDR *a, const char *text);                                     /* 0x4b42d0 */
char *gmrEditGetText(GMPADDR *a, char *out, unsigned size);                           /* 0x4b4470 */

int gmrSliderProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);   /* 0x4ba0c0 */
int gmrSliderSetup(GMPADDR *a, UINT_PTR title, FONT *font, float split);              /* 0x4bad10 */
int gmrSliderSetRange(GMPADDR *a, int min, int max, int step);                        /* 0x4bad70 */
int gmrSliderSet(GMPADDR *a, int value);                                              /* 0x4bae00 */
int gmrSliderGet(GMPADDR *a);                                                         /* 0x4bae40 */

int gmrButtonProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);   /* 0x4aa3f0 */
int gmrButtonSetStyle(GMPADDR *a, FONT *font, int race, int alt, int radio, int slot); /* 0x4ab2b0 */
int gmrButtonSetText(GMPADDR *a, UINT_PTR text);                                      /* 0x4ab3d0 */
int gmrButtonSetIndex(GMPADDR *a, int index, int back);                               /* 0x4ab410 */
int gmrButtonGetIndex(GMPADDR *a);                                                    /* 0x4ab450 */
int gmrButtonIsBack(GMPADDR *a);                                                      /* rebuild only */
int gmrButtonDisable(GMPADDR *a);                                                     /* 0x4ab310 */
int gmrButtonEnable(GMPADDR *a);                                                      /* 0x4ab350 */
int gmrProgressProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self); /* 0x4b8af0 */
int gmrProgressSetRange(GMPADDR *a, int min, int max, int step);                      /* 0x4b8f70 */
int gmrProgressSet(GMPADDR *a, int value);                                            /* 0x4b8fe0 */
int gmrHeaderProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);   /* 0x4b64b0 */
int gmrHeaderSetText(GMPADDR *a, UINT_PTR text);                                      /* 0x4b68c0 */
int gmrStaticProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);   /* 0x4bb420 */
int gmrStaticSetStyle(GMPADDR *a, FONT *font, unsigned textFlags, unsigned color, unsigned style); /* 0x4bb980 */
int gmrStaticSetText(GMPADDR *a, UINT_PTR text, ...);                                 /* 0x4bb8c0 */
int gmrStaticSetLine(GMPADDR *a, unsigned side, int on);                              /* 0x4bb9f0 */
int gmrStaticSetBlink(GMPADDR *a, float period);                                      /* 0x4bba70 */
int gmrShotListProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self); /* 0x4b90e0 */
int gmrShotListClear(GMPADDR *a);                                                     /* 0x4b9ae0 */
int gmrShotListSetStrips(GMPADDR *a, const float *left, const float *right, float width, float space); /* 0x4b9b90 */
int gmrShotListSetUV(GMPADDR *a, const float *uv);                                    /* 0x4b9c10 */
int gmrShotListSetExtTex(GMPADDR *a, int on);                                         /* 0x4b9c80 */
int gmrShotListSetNoClip(GMPADDR *a, int on);                                         /* 0x4b9cb0 */
int gmrShotListHideMain(GMPADDR *a, int on);                                          /* 0x4b9ce0 */
int gmrShotListSetAlpha(GMPADDR *a, float alpha);                                     /* 0x4b9d10 */
int gmrShotListMainShown(GMPADDR *a);                                                 /* 0x4b9d40 */
int gmrShotListAdd(GMPADDR *a, const char *thumb, const char *large, int value);      /* 0x4b9d70 */
int gmrShotListAddPictures(GMPADDR *a, const csiPICTURE *thumb, const csiPICTURE *large, int value); /* 0x4b9e90 */
int gmrShotListSelect(GMPADDR *a, int index, int animate);                            /* 0x4b9fa0 */
int gmrShotListCount(GMPADDR *a);                                                     /* 0x4ba0a0 */
int gmrMsgButtonProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self); /* 0x4cbe20 */
int gmrMsgButtonSet(GMPADDR *a, UINT_PTR text, int yes);                                /* 0x4cc160 */
int gmrEnumProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);     /* 0x4b4740 */
int gmrEnumSetup(GMPADDR *a, UINT_PTR title, FONT *font, float split, int mark);      /* 0x4b5a30 */
int gmrEnumSetSplit(GMPADDR *a, float split);                                         /* 0x4b5aa0 */
int gmrEnumSetFit(GMPADDR *a, int on);                                                /* 0x4b59d0 */
int gmrEnumSetWrap(GMPADDR *a, int on);                                               /* 0x4b5a00 */
int gmrEnumSetValueWidth(GMPADDR *a, float w);                                        /* 0x4b5af0 */
int gmrEnumSetNotifyAfter(GMPADDR *a, int on);                                        /* 0x4b5fa0 */
int gmrEnumClear(GMPADDR *a);                                                         /* 0x4b5b20 */
int gmrEnumAdd(GMPADDR *a, UINT_PTR text, int value);                                 /* 0x4b5b60 */
int gmrEnumSetColor(GMPADDR *a, int index, unsigned color);                           /* 0x4b5bd0 */
int gmrEnumFind(GMPADDR *a, const char *text);                                        /* 0x4b5c10 */
int gmrEnumOffOn(GMPADDR *a);                                                         /* 0x4b5c70 */
int gmrEnumNoYes(GMPADDR *a);                                                         /* 0x4b5cd0 */
int gmrEnumSelect(GMPADDR *a, int index, int animate);                                /* 0x4b5d30 */
int gmrEnumSelectValue(GMPADDR *a, int value, int animate);                           /* 0x4b5db0 */
int gmrEnumGetIndex(GMPADDR *a);                                                      /* 0x4b5e50 */
int gmrEnumGetPrev(GMPADDR *a);                                                       /* 0x4b5e70 */
int gmrEnumGetValue(GMPADDR *a, int index);                                           /* 0x4b5eb0 */
int gmrEnumCount(GMPADDR *a);                                                         /* 0x4b5ee0 */
int gmrEnumSetSlide(GMPADDR *a, unsigned flags);                                      /* 0x4b5f00 */
void gmrSlideInit(float *angle, float *dir, float *start);                            /* 0x4ac530 */
void gmrSlideOffset(float *r, float alpha, const float *dir, float angle, float start); /* 0x4ac660 */
void gmrArrowMark(unsigned color, float x, float y, int enabled, int right, int big);  /* 0x4ac710 */

#endif
