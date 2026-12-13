/* SPDX-License-Identifier: MIT */
#ifndef J250_SCAN_H
#define J250_SCAN_H
#define J250_INTF1_BASE 0x01A6B800U
#define J250_INTF1_BYTES 0xB4U
typedef struct {
    unsigned int first, total, frame, line, blank;
} J250_SCAN_SAMPLE;

/* Samsung MSM8917 DSI video timing. Vertical periods use pixel clocks.
 * Return the active line relative to the first visible row, or zero in blank.
 * Comparisons use multiplication to avoid out-of-line ARM division helpers. */
static inline int J250ScanDecode(unsigned int hs, unsigned int period,
    unsigned int start, unsigned int end, unsigned int skew, unsigned int horizontal,
    unsigned int frame, unsigned int raw, J250_SCAN_SAMPLE *out)
{
    unsigned int pitch=hs>>16, left=horizontal&65535U, right=horizontal>>16;
    unsigned int first=0,total=960,step;
    if(!out||pitch<540||pitch>4096||!(hs&65535U)||(hs&65535U)>=pitch||
       right>=pitch||right<left||right-left!=539U||skew>=pitch||
       start<skew||end<start||end>=period||end-start!=pitch*960U-1U||
       period>pitch*2048U||period<pitch*961U)return 0;
    for(step=2048;step;step>>=1){
        if((first+step)*pitch<=start-skew)first+=step;
        if((total+step)*pitch<=period)total+=step;
    }
    if(first*pitch+skew!=start||total*pitch!=period||raw>=total||first+960U>total)return 0;
    out->first=first;out->total=total;out->frame=frame;
    out->blank=raw<first||raw>=first+960U;
    out->line=out->blank?0:raw-first;
    return 1;
}
#endif
