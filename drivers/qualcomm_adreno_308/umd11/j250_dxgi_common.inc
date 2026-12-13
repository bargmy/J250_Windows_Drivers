/* SPDX-License-Identifier: MIT
 * Shared DXGI prefix assignments; compiled against each distinct WDK type. */
    g->pfnPresent=presentFrame;
    g->pfnGetGammaCaps=gammaCaps;
    g->pfnSetDisplayMode=mode;
    g->pfnSetResourcePriority=priority;
    g->pfnQueryResourceResidency=residency;
    g->pfnRotateResourceIdentities=rotateResources;
    g->pfnBlt=bltFrame;
