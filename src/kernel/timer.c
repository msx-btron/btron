#include "kernel.h"
#include "timer.h"
#include "task.h"
#include "tkdev_timer.h"
#include <kernel/rominfo.h>

EXPORT RELTIM_U	TIMER_PERIOD;

EXPORT LSYSTIM	current_time;	/* System operation time */
EXPORT LSYSTIM	real_time_ofs;	/* Actual time - System operation time */

LOCAL QUEUE	timer_queue;

EXPORT ER timer_initialize( void )
{
	INT	n, t[2];

	/* Get system information */
	n = _tk_get_cfn(SCTAG_TTIMPERIOD, t, 2);
	if ( n < 1 ) return E_SYS;
	if ( n < 2 ) t[1] = 0;
	TIMER_PERIOD = to_usec(t[0]) + t[1];
	if ( TIMER_PERIOD < MIN_TIMER_PERIOD
	  || TIMER_PERIOD > MAX_TIMER_PERIOD ) {
		return E_SYS;
	}

	current_time = real_time_ofs = ltoll(0);
	QueInit(&timer_queue);

	/* Start timer interrupt */
	start_hw_timer();

	return E_OK;
}

EXPORT void timer_shutdown( void )
{
	terminate_hw_timer();
}

EXPORT RELTIM_U adjust_time( void )
{
	return get_hw_timer_usec();
}

LOCAL void enqueue_tmeb( TMEB *event )
{
	QUEUE	*q;

	for ( q = timer_queue.next; q != &timer_queue; q = q->next ) {
		if ( ll_cmp(event->time, ((TMEB*)q)->time) < 0) {
			break;
		}
	}
	QueInsert(&event->queue, q);
}

EXPORT void timer_insert( TMEB *event, TMO_U tmout, CBACK callback, void *arg )
{
	event->callback = callback;
	event->arg = arg;

	if ( tmout == TMO_FEVR ) {
		QueInit(&event->queue);
	} else {

		event->time = ll_add( ll_add(current_time, ltoll(tmout)),
					uitoll(adjust_time()) );
		enqueue_tmeb(event);
	}
}

EXPORT void timer_insert_reltim( TMEB *event, RELTIM_U tmout, CBACK callback, void *arg )
{
	event->callback = callback;
	event->arg = arg;

	event->time = ll_add( ll_add(current_time, ultoll(tmout)),
				uitoll(adjust_time()) );
	enqueue_tmeb(event);
}

EXPORT void timer_insert_abs( TMEB *evt, LSYSTIM time, CBACK cback, void *arg )
{
	evt->callback = cback;
	evt->arg = arg;
	evt->time = time;
	enqueue_tmeb(evt);
}

EXPORT void timer_handler( void )
{
	TMEB	*event;

	clear_hw_timer_interrupt();		/* Clear timer interrupt */

	BEGIN_CRITICAL_SECTION;
	current_time = ll_add(current_time, uitoll(TIMER_PERIOD));

	if ( ctxtsk != NULL ) {
		/* Task at execution */
		if ( ctxtsk->sysmode > 0 ) {
			ctxtsk->stime += TIMER_PERIOD;
		} else {
			ctxtsk->utime += TIMER_PERIOD;
		}

		if ( schedtsk == ctxtsk ) {
			schedtsk = time_slice_schedule(ctxtsk);
			if ( schedtsk != ctxtsk ) {
				dispatch_request();
			}
		}
	}

	/* Execute event that passed occurring time. */
	while ( !isQueEmpty(&timer_queue) ) {
		event = (TMEB*)timer_queue.next;
		if ( ll_cmp(event->time, current_time) > 0 ) {
			break;
		}

		QueRemove(&event->queue);
		if ( event->callback != NULL ) {
			(*event->callback)(event->arg);
		}
	}

	END_CRITICAL_SECTION;

	end_of_hw_timer_interrupt();		/* Clear timer interrupt */
}
