#ifndef _TKDEV_TIMER_
#define _TKDEV_TIMER_

#include <kernel/syslib.h>
#include <kernel/sysinfo.h>
#include "tkdev_conf.h"

#include <drivers/broadcom/bcm283x.h>

#define	MIN_TIMER_PERIOD	10
#define	MAX_TIMER_PERIOD	50000

Inline void init_hw_timer( void )
{
	UW	n, imask;

	DI(imask);

	/* stop timer */
	out_w(ARM_T_CONTROL, 0);

	/* timer割り込み禁止 */
	DisableInt(VECNO_TIMER);

	/* timer clock を1MHzに設定 */
	/* (0xF9=249: timer clock=250MHz/(249+1)) */
	out_w(ARM_T_PREDIV, 0x000000F9);

	/* set counter */
	n = TIMER_PERIOD - 1;				/* TIMER_PERIOD[μsec] */
	out_w(ARM_T_LOAD, n);
	out_w(ARM_T_RELOAD, n);

	/* 割り込みフラグをクリア */
	out_w(ARM_T_IRQCNTL, 0);

	/* start timer count */
	/* Timer enable, 32bit timer, Interrupt enable, Free counter enable */
	out_w(ARM_T_CONTROL, 0x000002a2);

	/* enable timer */

	EI(imask);
}

Inline void start_hw_timer( void )
{
IMPORT	void	timer_handler_startup( void );

	/* set up timer */
	init_hw_timer();

	/* define interrupt handler */
	define_inthdr(VECNO_TIMER, timer_handler_startup);

	/* enable timer interrupt */
	SetIntMode(VECNO_TIMER, IM_ENA);
	ClearInt(VECNO_TIMER);
	EnableInt(VECNO_TIMER);
}

Inline void clear_hw_timer_interrupt( void )
{
	/* Clear timer interrupt */
	out_w(ARM_T_IRQCNTL, 0);

#if 1	/* 何故かこれを実行しないとトラップする??? */
	CheckInt(VECNO_TIMER);

#endif

#if 0	//////////
	/* Mask the current interrupt to allow multiple interrupts */
	out_w(IT0_IDS1, IRQM(IRQ_TIMER));

	/* Clear timer interrupt */
	out_w(IT0_IIR, IRQM(IRQ_TIMER));
#endif	///////////
}
Inline void end_of_hw_timer_interrupt( void )
{
#if 0	///////////
	/* Enable the current interrupt */
	out_w(IT0_IEN1, IRQM(IRQ_TIMER));
#endif	///////////
}

Inline void terminate_hw_timer( void )
{
	UW	imask;

	/* disable timer interrupt */
	DisableInt(VECNO_TIMER);

	DI(imask);

	/* stop timer */
	out_w(ARM_T_CONTROL, 0);

	EI(imask);
}

Inline UINT get_hw_timer_nsec( void )
{
#if 1
	return 0;
#else	/////////////
	UW	ofs, max, ovf, imask, d;

	DI(imask);

	d = in_w(DIVTIMTIN);

	max = in_w(TI_SET);
	do {
		ovf = in_w(IT0_RAW1) & IRQM(IRQ_TIMER);
		ofs = in_w(TI_RCR);
	} while ( ovf != (in_w(IT0_RAW1) & IRQM(IRQ_TIMER)) );
	if ( ovf != 0 ) ofs += max + 1;

	EI(imask);

	return ofs * 1000000000LL / TIN_CLK(d);
#endif	/////////////
}

Inline UINT get_hw_timer_usec( void )
{
#if 1
	return 0;
#else	/////////////
	UW	ofs, max, ovf, imask, d;

	DI(imask);

	d = in_w(DIVTIMTIN);

	max = in_w(TI_SET);
	do {
		ovf = in_w(IT0_RAW1) & IRQM(IRQ_TIMER);
		ofs = in_w(TI_RCR);
	} while ( ovf != (in_w(IT0_RAW1) & IRQM(IRQ_TIMER)) );
	if ( ovf != 0 ) ofs += max + 1;

	EI(imask);

	return (ofs + 1) * 1000000LL / TIN_CLK(d);
#endif	/////////////
}

#endif /* _TKDEV_TIMER_ */
