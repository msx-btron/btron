#ifndef __TK_SYSLIB_H__
#define __TK_SYSLIB_H__

#include <kernel/basic.h>
#include <kernel/typedef.h>

#ifndef __TK_SYSLIB_COMMON_H__
#define __TK_SYSLIB_COMMON_H__

#ifndef __TK_SYSLIB_DEPEND_H__
#define __TK_SYSLIB_DEPEND_H__

#include <kernel/errno.h>

#ifdef __cplusplus
extern "C" {
#endif

IMPORT UINT disint( void );
IMPORT UINT enaint( UINT intsts );
#define	DI(intsts)	( (intsts) = disint() )
#define	EI(intsts)	( enaint(intsts) )
#define	isDI(intsts)	( ((intsts) & 0x01c0) != 0 )

typedef UINT	INTVEC;

#define	DINTNO(intvec)	(intvec)	/* convert to interrupt definition number */

#define	IV_IRQ(n)	(  32 + (n) )	/* IRQ interrupt	0-95 */

IMPORT void SetIntMode( INTVEC intvec, UINT mode );

#define	IM_ENA		0x0001	/* interrupt pin enabled */
#define	IM_DIS		0x0000	/* interrupt pin disabled */
#define	IM_INV		0x0002	/* inverted logic */
#define	IM_LEVEL	0x0200	/* level */
#define	IM_EDGE		0x0000	/* edge */
#define	IM_HI		0x0000	/* high-level/leading-edge */
#define	IM_LOW		0x0100	/* low-level/trailing-edge */
#define	IM_BOTH		0x0400	/* both edge */
#define	IM_ASYN		0x0800	/* asynchronous */

IMPORT void EnableInt( INTVEC intvec );

IMPORT void DisableInt( INTVEC intvec );

IMPORT void ClearInt( INTVEC intvec );

IMPORT BOOL CheckInt( INTVEC intvec );

#define EndOfInt(intvec)

Inline void out_d( INT port, UD data )
{
	*(_UD*)port = data;
}
Inline void out_w( INT port, UW data )
{
	*(_UW*)port = data;
}
Inline void out_h( INT port, UH data )
{
	*(_UH*)port = data;
}
Inline void out_b( INT port, UB data )
{
	*(_UB*)port = data;
}

Inline UD in_d( INT port )
{
	return *(_UD*)port;
}
Inline UW in_w( INT port )
{
	return *(_UW*)port;
}
Inline UH in_h( INT port )
{
	return *(_UH*)port;
}
Inline UB in_b( INT port )
{
	return *(_UB*)port;
}

#ifdef __cplusplus
}
#endif
#endif /* __TK_SYSLIB_DEPEND_H__ */

#endif /* __TK_SYSLIB_COMMON_H__ */
#ifdef __cplusplus
extern "C" {
#endif

IMPORT ER SetTaskSpace( ID tskid );

IMPORT ER ChkSpaceR( CONST void *addr, INT len );
IMPORT ER ChkSpaceRW( CONST void *addr, INT len );
IMPORT ER ChkSpaceRE( CONST void *addr, INT len );
IMPORT INT ChkSpaceBstrR( CONST UB *str, INT max );
IMPORT INT ChkSpaceBstrRW( CONST UB *str, INT max );
IMPORT INT ChkSpaceTstrR( CONST TC *str, INT max );
IMPORT INT ChkSpaceTstrRW( CONST TC *str, INT max );

IMPORT ER LockSpace( CONST void *addr, INT len );
IMPORT ER UnlockSpace( CONST void *addr, INT len );

IMPORT INT CnvPhysicalAddr( CONST void *vaddr, INT len, void **paddr );

IMPORT INT GetDevConf( CONST UB *name, INT *val );
IMPORT INT GetSysConf( CONST UB *name, INT *val );

IMPORT void WaitUsec( UINT usec );	/* micro second wait */
IMPORT void WaitNsec( UINT nsec );	/* nano second wait */

#ifdef __cplusplus
}
#endif
#endif /* __TK_SYSLIB_H__ */
