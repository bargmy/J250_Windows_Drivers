/* SPDX-License-Identifier: MIT
 * Test-only, same-process bridge between separate genuine UM/KM header units.
 * No production ABI or Windows service is replaced by this interface. */
#ifndef J250_INTEGRATION_BRIDGE_H
#define J250_INTEGRATION_BRIDGE_H
#include <stdint.h>
uint32_t ITKmdInitialize(void);
uint32_t ITKmdShutdown(void);
uint32_t ITKmdCreateDevice(void);
uint32_t ITKmdDestroyDevice(void);
uint32_t ITKmdCreateContext(void);
uint32_t ITKmdDestroyContext(void);
uint32_t ITKmdQuery(void *,uint32_t);
uint32_t ITKmdAllocate(uint32_t,const void *,uint32_t,void *,uint32_t);
uint32_t ITKmdDestroyAllocation(uint32_t);
uint32_t ITKmdRender(const void *,uint32_t,const void *,uint32_t);
uint32_t ITKmdAssertions(void);
uint32_t ITKmdError(void);
uint32_t ITKmdExecuted(void);
#endif
