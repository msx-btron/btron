#include "sysinit.h"
#include "kernel.h"
#include <kernel/syslib.h>
#include <kernel/tmonitor.h>
#include <kernel/sysdef.h>
#include <kernel/sysinfo.h>
#include <kernel/rominfo.h>
#include <drivers/broadcom/devconf.h>
#include <rt/libstr.h>

EXPORT void DispProgress( W n )
{
}

EXPORT ER ROM_startup( void )
{
	INT	val[L_DEVCONF_VAL];
	W	n;

	/* Set SYSCONF/DEVCONF */
	SCInfo.sysconf = ROMInfo->sysconf;
	SCInfo.devconf = ROMInfo->devconf;

	/* Set debug mode */
	n = GetDevConf(DCTAG_DEBUGMODE, val);
	SCInfo.bm.c.debug = ( n >= 1 && val[0] > 0 )? 1: 0;

	/* Set boot device (no boot device) */
	SCInfo.bootdev[0] = '\0';

	return E_OK;
}

LOCAL void setExcStack( UW mode, UW stack )
{
#if defined(__arm__) && !defined(__aarch64__)
	Asm("	msr	cpsr_c, %1	\n"
	"	mov	sp, %0		\n"
	"	msr	cpsr_c, %2	"
	:: "l"(stack), "r"(mode|PSR_I|PSR_F), "i"(PSR_SVC|PSR_I|PSR_F));
#else
	(void)mode; (void)stack;
#endif
}

#define SYSCONF_VAL_MAX (16)

EXPORT ER init_device( void )
{
IMPORT	void	CountWaitUsec( void );	/* cntwus.c */

/* Low level memory manager information */
IMPORT	UW	lowmem_top;

	W	n;
	INT	v[SYSCONF_VAL_MAX];

	/* Compute loop count of micro second wait */
	CountWaitUsec();

#if 0		/* for debug */
	tm_putstring("*** debug ***\n");

	while (1) {
		int i;
		for (i=500; i>0; i--) WaitUsec(1000);	// 0.5秒待ち
		tm_putchar('a');
		if ((n++) & 1)
			tm_extsvc(TMEF_LED, 0x0001, 0, 0);	// LED on
		else
			tm_extsvc(TMEF_LED, 0x0000, 0, 0);	// LED off
	}
#endif

	/* Set stack for each exception mode */
	lowmem_top = (lowmem_top + 3) & ~0x00000003U; /* Alignment match */
	n = GetSysConf(SCTAG_ABTSTKSZ, v);	/* Abort (MMU) */
	n = ( n < 1 )? 64: v[0];
	lowmem_top += (n + 3) & ~0x00000003U;
	setExcStack(PSR_ABT, lowmem_top);

	n = GetSysConf(SCTAG_UNDSTKSZ, v);	/* Undefined order exception */
	n = ( n < 1 )? 64: v[0];
	lowmem_top += (n + 3) & ~0x00000003U;
	setExcStack(PSR_UND, lowmem_top);

	n = GetSysConf(SCTAG_IRQSTKSZ, v);	/* Interrupt (IRQ) */
	n = ( n < 1 )? 512: v[0];
	lowmem_top += (n + 3) & ~0x00000003U;
	setExcStack(PSR_IRQ, lowmem_top);

	n = GetSysConf(SCTAG_FIQSTKSZ, v);	/* Fast interrupt (FIQ) */
	n = ( n < 1 )? 128: v[0];
	lowmem_top += (n + 3) & ~0x00000003U;
	setExcStack(PSR_FIQ, lowmem_top);

	return E_OK;
}

EXPORT ER start_device( void )
{
	return E_OK;
}

EXPORT ER finish_device( void )
{
	return E_OK;
}

EXPORT ER restart_device( W mode )
{
	if ( mode == -1 ) {
		/* Reset and re-start (cold boot) */
#if USE_KERNEL_MESSAGE
		tm_putstring((UB*)"\n<< SYSTEM RESTART >>\n");
#endif
		tm_exit(-1);  /* no return */
		return E_OBJ;
	}

	if ( mode == -3 ) {
		/* Reboot (normal boot) */
		UB bdcmd[4 + L_DEVNM] = "bd ";
#if USE_KERNEL_MESSAGE
		tm_putstring((UB*)"\n<< SYSTEM REBOOT >>\n");
#endif
		STRNCAT((char*)bdcmd, (char*)SCInfo.bootdev, L_DEVNM);
		tm_command(bdcmd);	/* Normally no return */
		return E_OBJ;		/* When the BD command is an error */
	}

	if ( mode == -2 ) {
		return E_NOSPT; /* Unsupported */
	}

	if ( (mode & 0xff000000) == 0xff000000 ) {
		/* Re-start at specified time */
		return E_NOSPT;	/* Unsupported */
	}

	return E_PAR;
}
