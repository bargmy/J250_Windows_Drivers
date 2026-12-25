/* SPDX-License-Identifier: MIT */
#ifndef J250_PANEL_DAMAGE_H
#define J250_PANEL_DAMAGE_H
/* Inverse of rotated_present's texture coordinates. RECT ends are exclusive. */
static inline BOOLEAN panel_damage(RECT *r,RECT panel,ULONG rotation)
{
    RECT a=*r;
    if(a.left<0||a.top<0||a.right<=a.left||a.bottom<=a.top||
       a.right>panel.bottom||a.bottom>panel.right)return FALSE;
    if(rotation==D3DKMDT_VPPR_ROTATE270)
        *r=(RECT){panel.right-a.bottom,a.left,panel.right-a.top,a.right};
    else if(rotation==D3DKMDT_VPPR_ROTATE90)
        *r=(RECT){a.top,panel.bottom-a.right,a.bottom,panel.bottom-a.left};
    else return FALSE;
    return TRUE;
}
#endif
