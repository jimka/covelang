// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// expat's and pugixml's loops for the XML works (docs/performance.md), on the document at in->text. run.py compiles
// pugixml.cpp with the run's flags beside this file; expat is the system's library.
#include "../source/foreign.h"

#include <atomic>
#include <cstring>

#include <expat.h>

#include "pugixml.hpp"

namespace {

/** Where keep stores its pointer, as std::bench's sink. */
const void *volatile sink;

/** What std::bench::keep does: the compiler assumes that what p points to is read and changed here. */
inline void keep(const void *p) {
    sink = p;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

/** What a pass over a document found. */
struct Counts {
    uint64_t items;  // XML_ELEMENT for each element and 1 for each attribute
    size_t bytes;    // of the text and, for a sums loop, of the attributes' values
};

/** expat's handler of a start tag, which counts it and its attributes; with VALUES also the bytes of their values. */
template <bool VALUES> void on_element(void *data, const char *, const char **attributes) {
    Counts *counts = static_cast<Counts *>(data);
    counts->items += XML_ELEMENT;

    for (; attributes[0] != nullptr; attributes += 2) {  // a name and a value each
        counts->items++;

        if constexpr (VALUES) {
            counts->bytes += std::strlen(attributes[1]);
        }
    }
}

/** expat's handler of a piece of text. */
void on_text(void *data, const char *, int len) {
    static_cast<Counts *>(data)->bytes += (size_t)len;
}

/** What expat finds in the document at in->text, or nothing when it refuses it. */
template <bool VALUES> Counts read_expat(const Inputs *in) {
    Counts counts = {};
    XML_Parser parser = XML_ParserCreate(nullptr);
    XML_SetUserData(parser, &counts);
    XML_SetElementHandler(parser, on_element<VALUES>, nullptr);
    XML_SetCharacterDataHandler(parser, on_text);

    if (XML_Parse(parser, in->text, (int)in->text_len, XML_TRUE) != XML_STATUS_OK) {
        counts = {};
    }

    XML_ParserFree(parser);

    return counts;
}

/** pugixml's flags: its default ones, and text that is only spaces, which std::xml and expat report too. */
constexpr unsigned PUGI_FLAGS = pugi::parse_default | pugi::parse_ws_pcdata;

/** Adds what foreign.h says of an element, and of all in it, to counts. */
void add_element(Counts *counts, pugi::xml_node element) {
    counts->items += XML_ELEMENT;

    for (pugi::xml_attribute attribute : element.attributes()) {
        counts->items++;
        counts->bytes += std::strlen(attribute.value());
    }

    for (pugi::xml_node child : element.children()) {
        if (child.type() == pugi::node_element) {
            add_element(counts, child);
        } else if (child.type() == pugi::node_pcdata || child.type() == pugi::node_cdata) {
            counts->bytes += std::strlen(child.value());
        }
    }
}

}  // namespace

/** XML_Parse of in->text with a handler of start tags and one of text, n times; the last counts. */
extern "C" void expat_xml_read(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        Counts counts = read_expat<false>(in);
        keep(&counts);
        in->result = counts.items;
    }
}

/** The sums of what expat's handlers get. */
extern "C" void expat_xml_sums(Inputs *in, size_t) {
    Counts counts = read_expat<true>(in);
    in->result = counts.items;
    in->out_len = counts.bytes;
}

/** Whether expat finds a text well-formed. */
extern "C" bool expat_accepts(const char *text, size_t len) {
    XML_Parser parser = XML_ParserCreate(nullptr);
    bool good = XML_Parse(parser, text, (int)len, XML_TRUE) == XML_STATUS_OK;
    XML_ParserFree(parser);

    return good;
}

/** load_buffer of in->text into a tree and its end, n times; the root's name's length, since nothing is counted. */
extern "C" void pugi_xml_read(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        pugi::xml_document document;
        pugi::xml_parse_result result = document.load_buffer(in->text, in->text_len, PUGI_FLAGS, pugi::encoding_utf8);
        in->result = result ? std::strlen(document.document_element().name()) : 0;
        keep(&document);
    }
}

/** The sums of pugixml's tree. */
extern "C" void pugi_xml_sums(Inputs *in, size_t) {
    pugi::xml_document document;
    Counts counts = {};

    if (document.load_buffer(in->text, in->text_len, PUGI_FLAGS, pugi::encoding_utf8)) {
        add_element(&counts, document.document_element());
    }

    in->result = counts.items;
    in->out_len = counts.bytes;
}
