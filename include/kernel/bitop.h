#ifndef	__SYS_BITOP_H__
#define	__SYS_BITOP_H__

#include <kernel/basic.h>

#ifdef __cplusplus
extern "C" {
#endif

IMPORT void	BitClr( void *base, UW offset );
IMPORT void	BitSet( void *base, UW offset );
IMPORT void	BitNot( void *base, UW offset );

IMPORT BOOL	BitTest( const void *base, UW offset );

IMPORT W	BitSearch0( const void *base, W offset, W width ); /* Retrieve bit 0 */
IMPORT W	BitSearch1( const void *base, W offset, W width ); /* Retrieve bit 1 */

/* Faster BitSearch for aligned memory */
IMPORT W	BitSearch0_w( const UW *base, W offset, W width ); /* Retrieve bit 0 */
IMPORT W	BitSearch1_w( const UW *base, W offset, W width ); /* Retrieve bit 1 */

IMPORT void	BitsClr( void *base, W offset, W width );
IMPORT void	BitsSet( void *base, W offset, W width );

#ifdef __cplusplus
}
#endif
#endif /* __SYS_BITOP_H__ */
