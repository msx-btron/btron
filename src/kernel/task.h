#ifndef _TASK_
#define _TASK_

#ifndef __mtxcb__
#define __mtxcb__
typedef struct mutex_control_block	MTXCB;
#endif

#ifndef __tcb__
#define __tcb__
typedef struct task_control_block	TCB;
#endif

#include <kernel/queue.h>
#include <kernel/str_align.h>
#include "timer.h"
#include "winfo.h"

typedef enum {
	TS_NONEXIST	= 0,	/* Unregistered state */
	TS_READY	= 1,	/* RUN or READY state */
	TS_WAIT		= 2,	/* WAIT state */
	TS_SUSPEND	= 4,	/* SUSPEND state */
	TS_WAITSUS	= 6,	/* Both WAIT and SUSPEND state */
	TS_DORMANT	= 8	/* DORMANT state */
} TSTAT;

Inline BOOL task_alive( TSTAT state )
{
	return ( (state & (TS_READY|TS_WAIT|TS_SUSPEND)) != 0 );
}

#define int_priority(x)		( (INT)((x) - MIN_PRI) )
#define ext_tskpri(x)		( (PRI)((x) + MIN_PRI) )

struct task_control_block {
	QUEUE	tskque;		/* Task queue */
	ID	tskid;		/* Task ID */
	void	*exinf;		/* Extended information */
	ATR	tskatr;		/* Task attribute */
	FP	task;		/* Task startup address */
	ID	resid;		/* Assigned resource group ID */

	INT	stksz;		/* User stack size */
	INT	sstksz;		/* System stack size */

	INT	:0;		/* ### From here */
	UB	reqdct;
	B	isysmode;	/* Task operation mode initial value */
	H	sysmode;
	INT	:0;

	UB	ipriority;	/* Priority at task startup */
	UB	bpriority;	/* Base priority */
	UB	priority;	/* Current priority */

	UB /*TSTAT*/	state;	/* Task state (Int. expression) */

	BOOL	nodiswai:1;
	BOOL	klockwait:1;	/* TRUE at wait kernel lock */
	BOOL	klocked:1;	/* TRUE at hold kernel lock */

CONST	WSPEC	*wspec;		/* Wait specification */
	ID	wid;		/* Wait object ID */
	INT	wupcnt;		/* Number of wakeup requests queuing */
	INT	suscnt;		/* Number of SUSPEND request nests */
	ER	*wercd;		/* Wait error code set area */
	WINFO	winfo;		/* Wait information */
	TMEB	wtmeb;		/* Wait timer event block */
	UINT	waitmask;	/* Disabled wait factor */

#ifdef NUM_PORID
	RNO	wrdvno;		/* For creating rendezvous number */
#endif
#ifdef NUM_MTXID
	MTXCB	*mtxlist;	/* List of hold mutexes */
#endif
	UB	tskevt;		/* Task event occurrence state */

	SVCLOCK	svclock;	/* Kernel lock for Extended SVC exclusion */
	SVCLOCK	*svclocked;	/* List of lock */

	FP	texhdr;		/* Task exception handler */
	UINT	texmask;	/* Task exception which is enabled */
	UINT	pendtex;	/* Task exception which is now suspended */
	UINT	exectex;	/* Task exception in break processing */

	UH	texflg;		/* Task exception control flag */
#define TEX0_RUNNING	0x0001U
#define TEX1_RUNNING	0x0002U
#define SSFN_RUNNING	0x0004U

	ID	execssid:16;
#define BREAK_RAN	0x8000U	/* execssid MSB */

	RELTIM_U slicetime;	/* Maximum continuous execution time (us) */
	RELTIM_U slicecnt;	/* Continuous execution time counter (us) */

	RELTIM_U stime;		/* System execution time (us) */
	RELTIM_U utime;		/* User execution time (us) */

	void	*istack;	/* User stack pointer initial value */
	void	*isstack;	/* System stack pointer initial value */
#if TA_GP
	void	*gp;		/* Global pointer */
#endif
	_align64		/* alignment for CTXB.ssp */
	CTXB	tskctxb;	/* Task context block */
#if USE_OBJECT_NAME
	UB	name[OBJECT_NAME_LENGTH];	/* name */
#endif
};

#define DDS_ENABLE		(0)
#define DDS_DISABLE_IMPLICIT	(1)	/* set with implicit process */
#define DDS_DISABLE		(2)	/* set by tk_dis_dsp() */
IMPORT INT	dispatch_disabled;

IMPORT TCB	*ctxtsk;

IMPORT TCB	*schedtsk;

IMPORT TCB	*tcb_table;	/* Task control block */
IMPORT QUEUE	free_tcb;	/* FreeQue */

#define get_tcb(id)		( &tcb_table[INDEX_TSK(id)] )
#define get_tcb_self(id)	( ( (id) == TSK_SELF )? ctxtsk: get_tcb(id) )

IMPORT void make_dormant( TCB *tcb );

IMPORT void make_ready( TCB *tcb );

IMPORT void make_non_ready( TCB *tcb );

IMPORT void change_task_priority( TCB *tcb, INT priority );

IMPORT void rotate_ready_queue( INT priority );
IMPORT void rotate_ready_queue_run( void );

IMPORT TCB* time_slice_schedule( TCB *tcb );

#endif /* _TASK_ */
