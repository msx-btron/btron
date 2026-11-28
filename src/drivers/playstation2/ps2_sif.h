#ifndef PS2_SIF_H
#define PS2_SIF_H

#include <stdint.h>

typedef struct ps2_sif_rpc {
    void            *server;    /* IOP server cookie from BIND */
    void            *buf;       /* IOP send buffer (RPC extra dest) */
    void            *cbuf;
    volatile int     done;
    void           (*end)(void *arg);
    void            *end_arg;
} ps2_sif_rpc_t;

int  ps2_sif_init(void);
int  ps2_sif_ready(void);

int  ps2_sif_bind(uint32_t sid, ps2_sif_rpc_t *cli);

int  ps2_sif_call_rmode(ps2_sif_rpc_t *cli, int fno,
                        void *send, int send_size,
                        void *recv, int recv_size, int rmode,
                        void (*end)(void *), void *end_arg);

int  ps2_sif_call(ps2_sif_rpc_t *cli, int fno,
                  void *send, int send_size,
                  void *recv, int recv_size,
                  void (*end)(void *), void *end_arg);

void ps2_sif_flush_dcache(void);
void ps2_sif_invalidate_dcache(void);

#endif /* PS2_SIF_H */
