/* SPDX-License-Identifier: MIT
 * C translation of Mesa24.3 src/util/u_qsort.cpp's adapter.
 * Copyright (c) 2020 Intel Corporation.
 * See the pinned source archive for the original license notice.
 */
#include "util/u_qsort.h"
int util_qsort_adapter(void *context,const void *first,const void *second)
{
    const struct util_qsort_adapter_data *data=context;
    return data->compar(first,second,data->args);
}
