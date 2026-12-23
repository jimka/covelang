# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

# An argument for a header's transparent union parameter may have a member's type (spec 7.1): read from the header
# cache as from the header, judged by clang where it is a pointer of no member's type, and taken by std::net's socket
# calls under -D_GNU_SOURCE.

# The second run below reads the union from this cache, which no other check writes into.
export XDG_CACHE_HOME=$PWD/xdg

mkdir tu
cat >tu/tu.h <<'C'
typedef union { int *ints; long *longs; } Target __attribute__((__transparent_union__));
static inline const void *target_address(Target t) { return t.ints; }
C
cat >tu/main.cove <<'COVE'
import c "tu.h";
import std::io;

int main() {
    int i = 7;
    io::printf("%s\n", target_address(&i) == &i ? "yes" : "no");

    return 0;
}
COVE
prints yes "$COVE" run tu/main.cove
prints yes "$COVE" run tu/main.cove

# A pointer of no member's type is clang's to refuse, at the Cove line.
sed -i 's/int i = 7;/unsigned i = 7;/' tu/main.cove
fails "passing 'unsigned int *' to parameter of incompatible type 'Target'" "$COVE" run tu/main.cove
[[ $stderr == *"main.cove:"* ]]

# std::net's bind, getsockname, connect, accept4 and sendto take a socket address under -D_GNU_SOURCE.
cat >net.cove <<'COVE'
import std::net;
import std::io;
import std::types { size_t };

int main() {
    net::Address address, net::Error parsed = net::Address::parse("127.0.0.1:0");
    net::TcpListener listener, net::Error bound = net::TcpListener::bind(address);
    net::Address local, net::Error named = listener.local_address();
    net::TcpStream client, net::Error connected = net::TcpStream::connect(local);
    net::TcpStream server, _, net::Error accepted = listener.accept();
    net::UdpSocket udp, net::Error udp_bound = net::UdpSocket::bind(address);
    net::Address udp_local, net::Error udp_named = udp.local_address();
    net::Error sent = udp.send_to("hi", 2, udp_local);
    char buffer[2];
    size_t n, _, net::Error received = udp.receive_from(buffer, sizeof(buffer));
    bool closed = !server.close().failed() & !client.close().failed() & !listener.close().failed() &
                  !udp.close().failed();
    bool ok = !parsed.failed() && !bound.failed() && !named.failed() && !connected.failed() && !accepted.failed() &&
              !udp_bound.failed() && !udp_named.failed() && !sent.failed() && !received.failed() && n == 2 && closed;
    io::printf("%s\n", ok ? "ok" : "failed");

    return ok ? 0 : 1;
}
COVE
prints ok "$COVE" run --cflag -D_GNU_SOURCE net.cove
