"""Read the JFP worker timeline without fetching pixels or stopping rendering."""
import csv, html, pathlib, struct, sys, time

base = pathlib.Path(__file__).resolve().parent
from j250f_pyusb import open_device, mem_read

labels = """queue.wait scheduler.dequeue bindings.capture mutex.wait vm.validate context.switch
cache.before cache.after work.other draw.setup tile.preflight tile.vertices
tile.PM4 direct.PM4 ring.write fence.tiled reset.other clear.setup texture.copy
buffer.setup flip.setup cpu.blit diagnostics scheduler.complete tile.programs
gpu.init fence.flip fence.clear fence.copy fence.buffer fence.direct fence.init""".split()
labels.extend(['scheduler.lock','scheduler.release','scheduler.notify','queue.wake','draw.pair'])
labels.extend('tile.rptr tile.timestamp tile.idle flip.rptr flip.timestamp flip.idle DxgkCbNotifyInterrupt DxgkCbQueueDpc TargetSpan KeFlushIoBuffers.read KeFlushIoBuffers.write'.split())
labels.extend(['sync.enter','sync.return'])
address = 0xd800c500
size = 0xb00

def delta(a,b):
    return (a-b)&0xffffffff

def decode(data):
    magic,seq,hz,last = struct.unpack_from('<4I',data)
    versions={0x3150464a:(32,16),0x3250464a:(35,14),0x3350464a:(36,14),0x3450464a:(37,13)}
    versions[0x3550464a]=(48,9)
    versions[0x3650464a]=(50,9)
    if magic not in versions or seq!=last*2 or not hz or not last:
        return None
    N,capacity=versions[magic]
    data=data[:16+16*N+capacity*(3+N)*4]
    stats=list(struct.iter_unpack('<4I',data[16:16+16*N]))
    frames={r[0]:r[1:] for r in struct.iter_unpack(f'<{3+N}I',data[16+16*N:])
            if max(1,last-capacity+1)<=r[0]<=last}
    if last not in frames:
        return None
    return hz,last,stats,frames

def read(dev):
    data=mem_read(dev,address,size)
    if data[:16]!=mem_read(dev,address,16):
        return None
    if data[:4] in (b'JFP4',b'JFP5',b'JFP6'):
        n,c={b'JFP4':(37,13),b'JFP5':(48,9),b'JFP6':(50,9)}[data[:4]]
        read.eligibility=struct.unpack_from('<6I',data,16+16*n+c*(3+n)*4)
    return decode(data)

def monitor_on(dev):
    return struct.unpack('<I',mem_read(dev,0xd800c100+20*4,4))[0]==1

def report(first,last,frames,out):
    hz,start,a,_=first
    end=last[1]
    if end<=start or last[0]!=hz:
        raise RuntimeError('No new worker presentations or device restarted')
    ms=1000/hz
    elapsed=delta(frames[end][0],frames[start][0])*ms
    rows=[]
    for i,(before,after) in enumerate(zip(a,last[2])):
        calls,self_ticks,total=[delta(x,y) for x,y in zip(after[:3],before[:3])]
        if calls or i>=37:
            rows.append((labels[i],100*self_ticks*ms/elapsed,calls,self_ticks*ms/(end-start),
                          total*ms/calls if calls else 0,after[3]*ms))
    rows.sort(key=lambda r:-r[1])
    print(f'{end-start} worker presentations in {elapsed/1000:.2f}s; {(end-start)*1000/elapsed:.2f}/s')
    print('stage                self%   calls self_ms/frame incl_ms/call peak_ms(boot)')
    for name,pct,calls,avg,inc,peak in rows:
        print(f'{name:20} {pct:5.1f} {calls:7} {avg:13.3f} {inc:12.3f} {peak:13.3f}')
    print(f'Accounted wall time: {sum(r[1] for r in rows):.1f}%')
    if sum(r[1] for r in rows)>102:
        raise RuntimeError('Impossible self-time totals; check clock and counter integrity')
    timeline=[]
    for k in range(start+1,end+1):
        if k not in frames or k-1 not in frames:
            continue
        t,draws,*ticks=frames[k]
        prev=frames[k-1]
        timeline.append([k,delta(t,prev[0])*ms,delta(draws,prev[1]),*[x*ms for x in ticks]])
    print(f'Captured {len(timeline)}/{end-start} consecutive intervals')
    if timeline:
        for title,values in [('gap',[r[1] for r in timeline]),
                             ('worker excluding empty queue',[r[1]-r[3] for r in timeline])]:
            values.sort()
            print(title,'ms p50/p95/max',*[round(values[int((len(values)-1)*q)],1) for q in (.5,.95,1)])
    for row in sorted(timeline,key=lambda r:-r[1])[:5]:
        top=sorted(zip(row[3:],labels),reverse=True)[:4]
        print(f'#{row[0]} {row[1]:.1f}ms {row[2]} draws:',', '.join(f'{n} {v:.1f}ms' for v,n in top))
    out.mkdir(exist_ok=True,parents=True)
    with (out/'frames.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['frame','gap_ms','draws',*labels[:len(a)]])
        w.writerows(timeline)
    with (out/'stages.csv').open('w',newline='') as f:
        w=csv.writer(f)
        w.writerow(['stage','self_pct','calls','self_ms_per_frame','inclusive_ms_per_call','peak_ms_since_boot'])
        w.writerows(rows)
    # Keep quiet and slow frames; compare like draw counts across trials.
    with (out/'by_draws.csv').open('w',newline='') as f:
        from statistics import median
        w=csv.writer(f)
        stages=['queue.wait','fence.tiled','scheduler.notify','cache.before','cache.after']
        groups={'fence.tiled':labels[37:40],'fence.flip':labels[40:43],
                'scheduler.notify':labels[43:45]+labels[48:50],'cache.before':labels[45:48]}
        stages.append('fence.flip')
        indices=[3+labels.index(name) for name in stages if name in labels[:len(a)]]
        w.writerow(['draws','intervals','median_gap_ms','max_gap_ms',
                    *['median_'+labels[i-3]+'_ms' for i in indices]])
        for draws in sorted({r[2] for r in timeline}):
            group=[r for r in timeline if r[2]==draws]
            gaps=[r[1] for r in group]
            w.writerow([draws,len(group),median(gaps),max(gaps),
                         *[median(r[i]+sum(r[3+labels.index(child)] for child in groups.get(labels[i-3],[])
                                           if child in labels[:len(a)]) for r in group) for i in indices]])
    page=['<!doctype html><meta charset=utf-8><title>J250F worker profile</title>',
          '<style>body{background:#121927;color:#e5edf9;font:14px monospace}td,th{padding:5px;text-align:right}th{position:sticky;top:0;background:#23314c}td:first-child{text-align:left}table{border-collapse:collapse}</style>',
          '<h2>J250F · render worker</h2><p>Exclusive wall time by stage. Inclusive calls include children. Peak is since driver start.</p>',
          '<table><tr><th>Stage<th>Self %<th>Calls<th>Self ms/frame<th>Inclusive ms/call<th>Peak ms']
    if len(a)>=48:
        page.append('</table><p>wait_complete(): rptr = until ring consumption observed; timestamp = waiting for fence after ring; idle = still busy after both. Poll observations include scheduling delays, not shader timings. scheduler.notify = notify_source / DxgkCbSynchronizeExecution outside the two callbacks. KeFlushIoBuffers read/write = binding access before execution. by_draws.csv sums these children into their parents.</p><table><tr><th>Stage<th>Self %<th>Calls<th>Self ms/frame<th>Inclusive ms/call<th>Peak ms')
    for n,p,c,s,i,m in rows:
        page.append(f'<tr><td>{html.escape(n)}<td>{p:.1f}<td>{c}<td>{s:.3f}<td>{i:.3f}<td>{m:.2f}')
    page.append('</table><h2>Presentation gaps · exclusive ms</h2><p>Columns ranked by total cost. Red = 16.7 ms or more.</p><table><tr><th>ID<th>Gap<th>Draws')
    order=[labels.index(r[0]) for r in rows]
    page.extend(f'<th>{labels[i]}' for i in order)
    for r in timeline:
        page.append(f'<tr><td>{r[0]}<td>{r[1]:.1f}<td>{r[2]}')
        for i in order:
            x=r[i+3]
            page.append(f'<td style="background:rgba(210,60,35,{min(1,x/16.7):.2f})">{x:.2f}' if x else '<td>·')
    (out/'profile.html').write_text(''.join(page)+'</table>',encoding='utf8')
    print(out/'profile.html')

if __name__=='__main__':
    duration=float(sys.argv[1]) if len(sys.argv)>1 else 15
    if not 1<=duration<=120:
        sys.exit('Use 1..120 seconds to avoid ambiguous timer wraps')
    dev=open_device(0x1209,0x8919)
    if not monitor_on(dev):
        sys.exit('Monitor asleep. Wake the phone before sampling.')
    first=last=None
    frames={}
    start=time.monotonic()
    while time.monotonic()-start<duration:
        snap=read(dev)
        if snap:
            if first is None:
                first=snap
            last=snap
            frames.update(snap[3])
        time.sleep(.075)
    if not monitor_on(dev):
        sys.exit('Monitor went to sleep; discarded partial sample.')
    if not first:
        sys.exit('No stable JFP sample; check driver and display power')
    if last[1]<=first[1]:
        sys.exit('No new worker presentations with monitor on; check GPU status and input activity.')
    report(first,last,frames,base/'deep'/time.strftime('%Y%m%d-%H%M%S'))
    if hasattr(read,'eligibility'):
        print('Since boot: draw packets/primary/eligible/queued/second eligible/same target',
              *read.eligibility,'pairs',last[2][36][0])
