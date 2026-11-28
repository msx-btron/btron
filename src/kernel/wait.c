#include "kernel.h"
#include "task.h"
#include "wait.h"

Inline void make_non_wait( TCB *tcb )
{
	if ( tcb->state == TS_WAIT ) {
		make_ready(tcb);
	} else {
		tcb->state = TS_SUSPEND;
	}
}

Inline void wait_release( TCB *tcb )
{
	timer_delete(&tcb->wtmeb);
	QueRemove(&tcb->tskque);
	make_non_wait(tcb);
}

EXPORT void wait_release_ok( TCB *tcb )
{
	wait_release(tcb);
	*tcb->wercd = E_OK;
}

EXPORT void wait_release_ok_ercd( TCB *tcb, ER ercd )
{
	wait_release(tcb);
	*tcb->wercd = ercd;
}

EXPORT void wait_release_ng( TCB *tcb, ER ercd )
{
	wait_release(tcb);
	if ( tcb->wspec->rel_wai_hook != NULL ) {
		(*tcb->wspec->rel_wai_hook)(tcb);
	}
	*tcb->wercd = ercd;
}

EXPORT void wait_release_tmout( TCB *tcb )
{
	QueRemove(&tcb->tskque);
	make_non_wait(tcb);
	if ( tcb->wspec->rel_wai_hook != NULL ) {
		(*tcb->wspec->rel_wai_hook)(tcb);
	}
}

EXPORT void make_wait( TMO_U tmout, ATR atr )
{
	switch ( ctxtsk->state ) {
	  case TS_READY:
		make_non_ready(ctxtsk);
		ctxtsk->state = TS_WAIT;
		break;
	  case TS_SUSPEND:
		ctxtsk->state = TS_WAITSUS;
		break;
	}
	ctxtsk->nodiswai = ( (atr & TA_NODISWAI) != 0 )? TRUE: FALSE;
	timer_insert(&ctxtsk->wtmeb, tmout, (CBACK)wait_release_tmout, ctxtsk);
}

EXPORT void make_wait_reltim( RELTIM_U tmout, ATR atr )
{
	switch ( ctxtsk->state ) {
	  case TS_READY:
		make_non_ready(ctxtsk);
		ctxtsk->state = TS_WAIT;
		break;
	  case TS_SUSPEND:
		ctxtsk->state = TS_WAITSUS;
		break;
	}
	ctxtsk->nodiswai = ( (atr & TA_NODISWAI) != 0 )? TRUE: FALSE;
	timer_insert_reltim(&ctxtsk->wtmeb, tmout, (CBACK)wait_release_tmout, ctxtsk);
}

EXPORT void wait_delete( QUEUE *wait_queue )
{
	TCB	*tcb;

	while ( !isQueEmpty(wait_queue) ) {
		tcb = (TCB*)wait_queue->next;
		wait_release(tcb);
		*tcb->wercd = E_DLT;
	}
}

EXPORT ID wait_tskid( QUEUE *wait_queue )
{
	if ( isQueEmpty(wait_queue) ) {
		return 0;
	}

	return ((TCB*)wait_queue->next)->tskid;
}

EXPORT void gcb_make_wait( GCB *gcb, TMO_U tmout )
{
	ctxtsk->wid = gcb->objid;
	make_wait(tmout, gcb->objatr);
	if ( (gcb->objatr & TA_TPRI) != 0 ) {
		queue_insert_tpri(ctxtsk, &gcb->wait_queue);
	} else {
		QueInsert(&ctxtsk->tskque, &gcb->wait_queue);
	}
}

EXPORT void gcb_make_wait_with_diswai( GCB *gcb, TMO_U tmout )
{
	if ( is_diswai(gcb, ctxtsk, ctxtsk->wspec->tskwait) ) {
		*ctxtsk->wercd = E_DISWAI;
	} else {
		*ctxtsk->wercd = E_TMOUT;
		if ( tmout != TMO_POL ) {
			gcb_make_wait(gcb, tmout);
		}
	}
}

EXPORT void gcb_change_priority( GCB *gcb, TCB *tcb )
{
	QueRemove(&tcb->tskque);
	queue_insert_tpri(tcb, &gcb->wait_queue);
}

EXPORT TCB* gcb_top_of_wait_queue( GCB *gcb, TCB *tcb )
{
	TCB	*q;

	if ( isQueEmpty(&gcb->wait_queue) ) {
		return tcb;
	}

	q = (TCB*)gcb->wait_queue.next;
	if ( (gcb->objatr & TA_TPRI) == 0 ) {
		return q;
	}

	return ( tcb->priority < q->priority )? tcb: q;
}
