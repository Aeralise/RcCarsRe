/* src\net\netlist.c: the internet server list (GitHub issue 5; docs\serverlist.md) */
#ifndef NETLIST_H
#define NETLIST_H

void netListPoll(void);                     /* the join screen searches: the list fetched at most once a minute */
int netListGet(int i, unsigned long *ip, int *port);    /* the i-th game (ip in network order), 0 past the end */
int netListShare(const char *addr, int port, char *text, int size);   /* the host's /list: the line on the clipboard, the
                                             * list's page in the browser; text: what the host is told. addr "": unknown */

#endif
