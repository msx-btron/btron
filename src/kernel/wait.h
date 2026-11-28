#ifndef _WAIT_
#define _WAIT_

#include <kernel/queue.h>
#include "timer.h"
#include "task.h"

IMPORT void wait_release_ok( TCB *tcb );
IMPORT void wait_release_ok_ercd( TCB *tcb, ER ercd );
IMPORT void wait_release_ng( TCB *tcb, ER ercd );
IMPORT void wait_release_tmout( TCB *tcb );

Inline void wait_cancel( TCB *tcb )
{
	timer_delete(&tcb->wtmeb);
	QueRemove(&tcb->tskque);
}

IMPORT void make_wait( TMO_U tmout, ATR atr );
IMPORT void make_wait_reltim( RELTIM_U tmout, ATR atr );

IMPORT void wait_delete( QUEUE *wait_queue );

IMPORT ID wait_tskid( QUEUE *wait_queue );

Inline void queue_insert_tpri( TCB *tcb, QUEUE *queue )
{
	QUEUE *q;
	QUEUE *start, *end;
	UB val;
	W offset;

	start = end = queue;
	val = tcb->priority;
	offset = offsetof(TCB,priority);

	for ( q = start->next; q != end; q = q->next ) {
		if ( *(UB*)((VB*)q + offset) > val ) {
			break;
		}
	}

	QueInsert(&tcb->tskque, q);
}

typedef struct generic_control_block {
	QUEUE	wait_queue;	/* Wait queue */
	ID	objid;		/* Object ID */
	void	*exinf;		/* Extended information */
	ATR	objatr;		/* Object attribute */
	/* It is OK to have another field after this point, */
	/* but it is not used for generic operation routines. */
} GCB ;

IMPORT void gcb_make_wait( GCB *gcb, TMO_U tmout );

Inline BOOL is_diswai( GCB *gcb, TCB *tcb, UINT tskwait )
{
	return ( (tcb->waitmask & tskwait) != 0
	      && (gcb->objatr & TA_NODISWAI) == 0 );
}

IMPORT void gcb_make_wait_with_diswai( GCB *gcb, TMO_U tmout );

IMPORT void gcb_change_priority( GCB *gcb, TCB *tcb );

IMPORT TCB* gcb_top_of_wait_queue( GCB *gcb, TCB *tcb );

#endif /* _WAIT_ */
