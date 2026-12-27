/* SPDX-License-Identifier: Apache-2.0 */

#ifndef D213_CHECKS_H
#define D213_CHECKS_H

#include <rtthread.h>
#include <rtdevice.h>
#include <rthw.h>
#include <utest.h>

int getest(void);
int nandcheck(void);
int sdcheck(int argc, char **argv);
int sdlimits(void);
int cantest(int argc, char **argv);
int keyadc(void);
int i2ccheck(void);
int fpcheck(void);
int irqcheck(void);
int rtccheck(void);
int wdtcheck(void);
int pwmcheck(void);

#endif
