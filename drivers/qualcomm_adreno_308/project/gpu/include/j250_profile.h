/* SPDX-License-Identifier: MIT */
#pragma once
#ifdef J250_WP81_TIMING
/* One writer: render worker. Child time is excluded from parent self time. */
enum j250_stage {
    JP_QUEUE, JP_DEQUEUE, JP_CAPTURE, JP_MUTEX, JP_VALIDATE, JP_SWITCH,
    JP_PRECACHE, JP_POSTCACHE, JP_DECODE, JP_DRAW, JP_PREFLIGHT, JP_VERTICES,
    JP_GMEM, JP_DIRECT, JP_RING, JP_FENCE, JP_RESET, JP_CLEAR, JP_COPY,
    JP_BUFFER, JP_FLIP, JP_CPU_BLIT, JP_TRACE, JP_COMPLETE, JP_PROGRAM,
    JP_UPLOAD, JP_WAIT_FLIP, JP_WAIT_CLEAR, JP_WAIT_COPY, JP_WAIT_BUFFER,
    JP_WAIT_DIRECT, JP_WAIT_INIT, JP_ADAPTER, JP_RELEASE, JP_NOTIFY, JP_WAKE, JP_PAIR,
    JP_TILE_RING, JP_TILE_TS, JP_TILE_BUSY, JP_FLIP_RING, JP_FLIP_TS, JP_FLIP_BUSY,
    JP_INTERRUPT, JP_DPC, JP_SPAN, JP_READ_FLUSH, JP_WRITE_FLUSH,
    JP_SYNC_ENTER, JP_SYNC_RETURN, JP_LEGACY, JP_SCAN, JP_TILEBODY, JP_FLUSHLOOP, JP_PACE,
    JP_FIFO_WAIT, JP_SPACE_WAIT, JP_COUNT
};
struct jp_stat { uint32_t calls,self,total,peak; };
struct jp_frame { uint32_t id,end,draws,self[JP_COUNT]; };
struct jp_scan {
    uint32_t id,token,source,scanout,nonblack[2],different[2];
};
struct jp_input { uint32_t size,token,coverage; };
/* JFPC replaces only the sixth worker frame. Scan, error and memory
 * pressure records keep their previous offsets. All counters cumulative. */
struct jp_detail {
    uint32_t drains[16],uploads,depth_jobs,depth_draws,vertices,commands,refs;
    uint32_t batches[5],depth_drains[16];
    uint32_t cache_calls[7],cache_kib[7],clears,copies,untagged;
};
_Static_assert(sizeof(struct jp_detail)==sizeof(struct jp_frame),"detail slot");
struct jp_page {
    uint32_t magic,seq,hz,frames;
    struct jp_stat stats[JP_COUNT];
    struct jp_frame ring[5];
    struct jp_detail detail;
    uint32_t eligibility[6];
    uint32_t failure[6];
    uint32_t triples;
    uint32_t tile_cycles[4];
    struct jp_scan scan[6];
    struct jp_input inputs[12];
    uint32_t input_count,lines;
};
struct jp_state {
    struct jp_detail detail;
    struct jp_scan scan;
    struct jp_input inputs[12];
    uint32_t next_writer;
    uint32_t input_count,lines;
    uint32_t ring_start;
    uint32_t triples;
    uint32_t tile_cycles[4];
    uint32_t eligibility[6];
    struct jp_stat stats[JP_COUNT];
    struct jp_frame frame;
    uint32_t last,depth;
    struct {uint32_t start,id;} stack[12];
};
void jp_start(struct jp_state *,uint32_t);
void jp_stop(struct jp_state *);
static inline void jp_cleanup(struct jp_state **p){jp_stop(*p);}
#define JP_SCOPE(name,ctx,id) struct jp_state *name __attribute__((cleanup(jp_cleanup)))=(ctx); jp_start(name,id)
#define JP_RUN(ctx,id,expr) do { JP_SCOPE(jp_local,ctx,id); expr; } while(0)
#else
#define JP_SCOPE(name,ctx,id) ((void)0)
#define JP_RUN(ctx,id,expr) do { expr; } while(0)
#endif
