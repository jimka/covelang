// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// upb's loops for the works of generated Protocol Buffers code (docs/performance.md), on the message at in->text and the
// kept one at in->map. upb is a C library, which run.py compiles with the run's flags beside this file. It walks tables
// that it builds from a schema in binary form, so that no code is generated for it.
#include "../source/foreign.h"

#include <stdatomic.h>
#include <stdlib.h>

#include "google/protobuf/descriptor.upb.h"
#include "upb/mem/arena.h"
#include "upb/reflection/def.h"
#include "upb/wire/decode.h"
#include "upb/wire/encode.h"

/** Where a pass decodes or encodes: 64 MiB, more than any work needs, so that upb's arena asks for no other memory. */
enum { BLOCK = 64 << 20 };

/** A message type with one message of it, which the encoding loop writes. */
typedef struct Messages {
    upb_DefPool *schema;
    const upb_MiniTable *table;
    upb_Arena *arena;       // of `message`
    upb_Message *message;
    char *block;            // for what a pass makes, over and over
    const char *written;    // in `block`
} Messages;

/** Where keep stores its pointer, as std::bench's sink. */
static const void *volatile sink;

/** What std::bench::keep does: the compiler assumes that what p points to is read and changed here. */
static inline void keep(const void *p) {
    sink = p;
    atomic_signal_fence(memory_order_seq_cst);
}

/** Decodes a message into `arena`, its texts being views of the input as std's are; null when it is not right. */
static upb_Message *decode(const Messages *m, const char *text, size_t len, int options, upb_Arena *arena) {
    upb_Message *message = upb_Message_New(m->table, arena);
    upb_DecodeStatus status =
        upb_Decode(text, len, message, m->table, NULL, options | kUpb_DecodeOption_AliasString, arena);

    return status == kUpb_DecodeStatus_Ok ? message : NULL;
}

void *upb_messages_new(const Inputs *in, const char *schema, size_t schema_len, const char *name) {
    Messages *m = calloc(1, sizeof(*m));
    m->schema = upb_DefPool_New();
    m->arena = upb_Arena_New();
    m->block = malloc(BLOCK);
    google_protobuf_FileDescriptorSet *set = google_protobuf_FileDescriptorSet_parse(schema, schema_len, m->arena);
    size_t count = 0;
    const google_protobuf_FileDescriptorProto *const *files = google_protobuf_FileDescriptorSet_file(set, &count);
    upb_Status status;
    upb_Status_Clear(&status);

    if (count == 1 && upb_DefPool_AddFile(m->schema, files[0], &status)) {
        m->table = upb_MessageDef_MiniTable(upb_DefPool_FindMessageByName(m->schema, name));
        m->message = decode(m, in->text, in->text_len, 0, m->arena);
    }

    if (m->message == NULL) {
        upb_messages_free(m);

        return NULL;
    }

    return m;
}

void upb_messages_free(void *messages) {
    Messages *m = messages;
    upb_Arena_Free(m->arena);
    upb_DefPool_Free(m->schema);
    free(m->block);
    free(m);
}

void upb_messages_decode(Inputs *in, size_t n) {
    const Messages *m = in->map;
    in->result = 0;

    for (size_t i = 0; i < n; i++) {
        upb_Arena *arena = upb_Arena_Init(m->block, BLOCK, &upb_alloc_global);
        const upb_Message *message = decode(m, in->text, in->text_len, 0, arena);
        keep(message);
        in->result = message != NULL;
        upb_Arena_Free(arena);
    }
}

void upb_messages_encode(Inputs *in, size_t n) {
    Messages *m = in->map;
    size_t len = 0;

    for (size_t i = 0; i < n; i++) {
        upb_Arena *arena = upb_Arena_Init(m->block, BLOCK, &upb_alloc_global);
        char *text = NULL;

        if (upb_Encode(m->message, m->table, 0, arena, &text, &len) != kUpb_EncodeStatus_Ok) {
            len = 0;
        }

        keep(text);
        m->written = text;
        upb_Arena_Free(arena);    // which leaves the block as it is
    }

    in->result = len;
}

const char *upb_messages_written(const void *messages) { return ((const Messages *)messages)->written; }

bool upb_messages_accept(const void *messages, const char *text, size_t len) {
    const Messages *m = messages;
    upb_Arena *arena = upb_Arena_Init(m->block, BLOCK, &upb_alloc_global);
    bool right = decode(m, text, len, kUpb_DecodeOption_CheckRequired, arena) != NULL;
    upb_Arena_Free(arena);

    return right;
}
