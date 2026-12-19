// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The Microsoft source annotations DirectXMath's headers use, empty: Linux has no sal.h, and the annotations only
// inform Microsoft's code analysis. Written for this repository, not part of DirectXMath.
#pragma once
#define _In_
#define _In_reads_(n)
#define _In_reads_bytes_(n)
#define _Out_
#define _Out_opt_
#define _Out_writes_(n)
#define _Out_writes_bytes_(n)
#define _Success_(x)
#define _Use_decl_annotations_
#define _Analysis_assume_(x)
