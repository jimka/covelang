// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// protozero's loops for the Protocol Buffers works (docs/performance.md), on the message at in->text or the items at
// in->map. protozero is only headers, which this file compiles with the run's flags.
#include "../source/foreign.h"

#include <atomic>
#include <cstring>
#include <string>

#include <protozero/pbf_reader.hpp>
#include <protozero/pbf_writer.hpp>

namespace {

using protozero::pbf_reader;
using protozero::pbf_writer;

/** Where keep stores its pointer, as std::bench's sink. */
const void *volatile sink;

/** What std::bench::keep does: the compiler assumes that what p points to is read and changed here. */
inline void keep(const void *p) {
    sink = p;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

/** What foreign.h says that a read loop counts. */
struct Counts {
    uint64_t fields;
    uint64_t numbers;
    uint64_t bytes;
};

/** The bits of a double, which is how its value is added up. */
uint64_t bits_of(double value) {
    uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));

    return bits;
}

/** Adds up a packed run, or what else a range of numbers holds. */
template <typename Range> uint64_t sum_of(const Range &range) {
    uint64_t sum = 0;

    for (auto value : range) {
        sum += (uint64_t)value;
    }

    return sum;
}

/** Reads one item, whose fields foreign.h's ProtobufItem lists. */
void read_item(Counts *counts, pbf_reader item) {
    while (item.next()) {
        counts->fields++;

        switch (item.tag()) {
        case 1:
            counts->numbers += (uint64_t)item.get_int32();
            break;
        case 2:
            counts->bytes += item.get_view().size();
            break;
        case 3:
            counts->numbers += bits_of(item.get_double());
            break;
        case 4:
            counts->numbers += sum_of(item.get_packed_int32());
            break;
        case 5:
            counts->numbers += item.get_bool();
            break;
        case 6:
            counts->numbers += (uint64_t)item.get_int64();
            break;
        default:
            item.skip();
        }
    }
}

/** Reads the message of items. */
Counts read_items(const Inputs *in) {
    Counts counts = {};
    pbf_reader items{in->text, in->text_len};

    while (items.next()) {
        counts.fields++;

        if (items.tag() == 1) {
            read_item(&counts, items.get_message());
        } else {
            items.skip();
        }
    }

    return counts;
}

/** Reads a feature of a map tile: its id, tags, type and geometry. */
void read_feature(Counts *counts, pbf_reader feature) {
    while (feature.next()) {
        counts->fields++;

        switch (feature.tag()) {
        case 1:
            counts->numbers += feature.get_uint64();
            break;
        case 2:
        case 4:
            counts->numbers += sum_of(feature.get_packed_uint32());
            break;
        case 3:
            counts->numbers += feature.get_uint32();
            break;
        default:
            feature.skip();
        }
    }
}

/** Reads a value of a map tile, one field of several types. */
void read_value(Counts *counts, pbf_reader value) {
    while (value.next()) {
        counts->fields++;

        switch (value.tag()) {
        case 1:
            counts->bytes += value.get_view().size();
            break;
        case 3:
            counts->numbers += bits_of(value.get_double());
            break;
        case 4:
            counts->numbers += (uint64_t)value.get_int64();
            break;
        case 5:
            counts->numbers += value.get_uint64();
            break;
        case 7:
            counts->numbers += value.get_bool();
            break;
        default:
            value.skip();
        }
    }
}

/** Reads a map tile, whose field 3 is a layer. */
Counts read_tile(const Inputs *in) {
    Counts counts = {};
    pbf_reader tile{in->text, in->text_len};

    while (tile.next()) {
        counts.fields++;

        if (tile.tag() != 3) {
            tile.skip();
            continue;
        }

        pbf_reader layer = tile.get_message();

        while (layer.next()) {
            counts.fields++;

            switch (layer.tag()) {
            case 1:
            case 3:
                counts.bytes += layer.get_view().size();
                break;
            case 2:
                read_feature(&counts, layer.get_message());
                break;
            case 4:
                read_value(&counts, layer.get_message());
                break;
            case 5:
            case 15:
                counts.numbers += layer.get_uint32();
                break;
            default:
                layer.skip();
            }
        }
    }

    return counts;
}

/** Reads packed varints. */
Counts read_packed(const Inputs *in) {
    Counts counts = {};
    pbf_reader reader{in->text, in->text_len};

    while (reader.next()) {
        counts.fields++;
        counts.numbers += sum_of(reader.get_packed_uint64());
    }

    return counts;
}

/** Runs a read loop n times, and gives what the last pass counted. */
template <Counts (*READ)(const Inputs *)> void read_times(Inputs *in, size_t n) {
    Counts counts = {};

    for (size_t i = 0; i < n; i++) {
        counts = READ(in);
        keep(&counts);
    }

    in->result = counts.numbers;
    in->out_len = counts.fields * PROTOBUF_FIELD + counts.bytes;
}

/** What the write loops wrote last. */
std::string written;

/** Copies a feature of a map tile into a layer. */
void copy_feature(pbf_writer *layer, pbf_reader feature) {
    pbf_writer copy{*layer, 2};

    while (feature.next()) {
        switch (feature.tag()) {
        case 1:
            copy.add_uint64(1, feature.get_uint64());
            break;
        case 2:
        case 4: {
            protozero::packed_field_uint32 run{copy, feature.tag()};

            for (uint32_t value : feature.get_packed_uint32()) {
                run.add_element(value);
            }

            break;
        }
        case 3:
            copy.add_uint32(3, feature.get_uint32());
            break;
        default:
            feature.skip();
        }
    }
}

/** Copies a layer of a map tile into a tile. */
void copy_layer(pbf_writer *tile, pbf_reader layer) {
    pbf_writer copy{*tile, 3};

    while (layer.next()) {
        const auto number = layer.tag();

        switch (number) {
        case 1:
        case 3:
        case 4:
            copy.add_bytes(number, layer.get_view());
            break;
        case 2:
            copy_feature(&copy, layer.get_message());
            break;
        case 5:
        case 15:
            copy.add_uint32(number, layer.get_uint32());
            break;
        default:
            layer.skip();
        }
    }
}

}  // namespace

extern "C" void pz_read_items(Inputs *in, size_t n) {
    read_times<read_items>(in, n);
}

extern "C" void pz_read_tile(Inputs *in, size_t n) {
    read_times<read_tile>(in, n);
}

extern "C" void pz_read_packed(Inputs *in, size_t n) {
    read_times<read_packed>(in, n);
}

/** The items at in->map into a std::string that keeps its memory, n times. */
extern "C" void pz_write_items(Inputs *in, size_t n) {
    const auto *items = static_cast<const ProtobufItem *>(in->map);

    for (size_t i = 0; i < n; i++) {
        written.clear();
        pbf_writer writer{written};

        for (size_t k = 0; k < PROTOBUF_ITEMS; k++) {
            const ProtobufItem &item = items[k];
            pbf_writer message{writer, 1};
            message.add_int32(1, item.id);
            message.add_string(2, item.name, item.name_len);
            message.add_double(3, item.price);
            message.add_packed_int32(4, item.tags, item.tags + item.tag_count);  // nothing for no tags

            if (item.in_stock) {
                message.add_bool(5, true);
            }

            message.add_int64(6, item.updated);
        }

        keep(written.data());
    }

    in->result = written.size();
}

/** The map tile at in->text, each field read and written again, n times. */
extern "C" void pz_copy_tile(Inputs *in, size_t n) {
    for (size_t i = 0; i < n; i++) {
        written.clear();
        pbf_writer writer{written};
        pbf_reader tile{in->text, in->text_len};

        while (tile.next()) {
            if (tile.tag() == 3) {
                copy_layer(&writer, tile.get_message());
            } else {
                tile.skip();
            }
        }

        keep(written.data());
    }

    in->result = written.size();
}

extern "C" const char *pz_written() {
    return written.data();
}

/** Whether protozero steps to the end of a message. */
extern "C" bool pz_accepts(const char *text, size_t len) {
    try {
        pbf_reader reader{text, len};

        while (reader.next()) {
            if (reader.wire_type() == protozero::pbf_wire_type::varint) {
                reader.get_uint64();
            } else {
                reader.skip();
            }
        }
    } catch (const protozero::exception &) {
        return false;
    }

    return true;
}
