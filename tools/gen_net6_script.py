#!/usr/bin/env python3
"""A scripted IPv6 conversation for tests/net6_test.c, built independently in Python (its own EUI-64, packet builders and ones-complement checksum).
Lines: time MS | start | rx HEX | tx HEX (the stack must transmit exactly this frame next) | notx | ping6 DST_HEX ID SEQ LEN | pingok | pingnone | udpopen PORT | udpsend DST_HEX PORT DATA_HEX | udprecv SRC_HEX PORT DATA_HEX | udpnone | stat NAME MIN
usage: gen_net6_script.py OUTFILE"""
import ipaddress, struct, sys
out = open(sys.argv[1], "w")
def emit(*a): out.write(" ".join(str(x) for x in a) + "\n")
MAC = bytes.fromhex("525400123456"); RMAC = bytes.fromhex("5255ac100002"); PMAC = bytes.fromhex("0a0b0c0d0e0f")
def eui(mac): return bytes([mac[0] ^ 2]) + mac[1:3] + b"\xff\xfe" + mac[3:]
LL = b"\xfe\x80" + bytes(6) + eui(MAC)
RLL = b"\xfe\x80" + bytes(6) + eui(RMAC)
PREFIX = ipaddress.IPv6Address("fec0::").packed
GLOBAL = PREFIX[:8] + eui(MAC)
GW = ipaddress.IPv6Address("fec0::2").packed
PEER = ipaddress.IPv6Address("fec0::77").packed
FAR = ipaddress.IPv6Address("2001:db8::1").packed
ALLNODES = ipaddress.IPv6Address("ff02::1").packed; ALLROUTERS = ipaddress.IPv6Address("ff02::2").packed
def snm(a): return ipaddress.IPv6Address("ff02::1:ff00:0").packed[:13] + a[13:]
def mmac(a): return b"\x33\x33" + a[12:]
def csum(src, dst, nh, data):
    pseudo = src + dst + struct.pack(">IxxxB", len(data), nh)
    d = pseudo + data + (b"\0" if len(data) % 2 else b"")
    s = sum(struct.unpack(">%dH" % (len(d) // 2), d)); 
    while s >> 16: s = (s & 0xFFFF) + (s >> 16)
    return (~s) & 0xFFFF
def ip6(src, dst, nh, payload, hop=64): return struct.pack(">IHBB", 0x60000000, len(payload), nh, hop) + src + dst + payload
def eth(dmac, smac, packet): return dmac + smac + b"\x86\xdd" + packet
def icmp(src, dst, typ, body, hop=255, code=0, bad=False):
    m = bytes([typ, code, 0, 0]) + body; c = csum(src, dst, 58, m) ^ (1 if bad else 0); m = m[:2] + struct.pack(">H", c) + m[4:]
    return ip6(src, dst, 58, m, hop)
def udp(src, dst, sp, dp, data, zero=False, bad=False):
    h = struct.pack(">HHHH", sp, dp, 8 + len(data), 0) + data; c = csum(src, dst, 17, h)
    c = 0 if zero else ((c or 0xFFFF) ^ (1 if bad else 0)); return ip6(src, dst, 17, h[:6] + struct.pack(">H", c) + data)
def ra(src=RLL, lifetime=1800, plen=64, aflag=0xC0, pfx=PREFIX, hop=255, slla=RMAC, bad=False):
    body = bytes([64, 0]) + struct.pack(">HII", lifetime, 0, 0)
    opts = (b"\x01\x01" + slla if slla else b"") + b"\x03\x04" + bytes([plen, aflag]) + struct.pack(">II", 86400, 14400) + bytes(4) + pfx
    return icmp(src, ALLNODES, 134, body + opts, hop=hop, bad=bad)
def ns(src, dst, target, slla=None, hop=255): return icmp(src, dst, 135, bytes(4) + target + (b"\x01\x01" + slla if slla else b""), hop=hop)
def na(src, dst, target, tlla, flags=0x60): return icmp(src, dst, 136, bytes([flags, 0, 0, 0]) + target + b"\x02\x01" + tlla)
def echo(src, dst, typ, ident, seq, n): return icmp(src, dst, typ, struct.pack(">HH", ident, seq) + bytes(i & 255 for i in range(n)), hop=64)
H = lambda b: b.hex()
def rx(dmac, smac, pkt): emit("rx", H(eth(dmac, smac, pkt)))
def tx(dmac, pkt): emit("tx", H(eth(dmac, MAC, pkt)))

emit("time", 1000); emit("start")
tx(mmac(ALLROUTERS), icmp(LL, ALLROUTERS, 133, bytes(4) + b"\x01\x01" + MAC))                              # router solicitation
# forgeries before any real router: an advertisement with the wrong hop limit, from a global address, with a bad checksum, with a prefix of length 48 or no A flag
rx(MAC, RMAC, ra(hop=64)); rx(MAC, RMAC, ra(src=GW)); rx(MAC, RMAC, ra(bad=True)); emit("stat", "ra_in", 0)
WOULD = PREFIX[:8] + eui(MAC)
rx(MAC, RMAC, ra(plen=48)); rx(mmac(snm(WOULD)), PMAC, ns(PEER, snm(WOULD), WOULD, PMAC)); emit("notx")                # a router, but a /48 is not usable: no global address, so a solicitation for it is not ours
rx(MAC, RMAC, ra(aflag=0x80)); rx(mmac(snm(WOULD)), PMAC, ns(PEER, snm(WOULD), WOULD, PMAC)); emit("notx")              # on-link only (no A flag): no SLAAC either
emit("notx")
rx(MAC, RMAC, ra(slla=None)); emit("notx")                                                                  # the same router without the address option: the frame's source MAC is used
# a neighbour solicitation for our global address (solicited-node multicast), with and without a source link-layer option
rx(mmac(snm(GLOBAL)), PMAC, ns(PEER, snm(GLOBAL), GLOBAL, PMAC)); tx(PMAC, na(GLOBAL, PEER, GLOBAL, MAC, 0x60))
rx(mmac(snm(LL)), PMAC, ns(PEER, snm(LL), LL)); tx(PMAC, na(LL, PEER, LL, MAC, 0x60))                       # link-local target; the peer is remembered from the frame's MAC
rx(mmac(snm(GLOBAL)), PMAC, ns(PEER, snm(GLOBAL), GLOBAL, PMAC, hop=64)); emit("notx")                       # hop limit 64: off-link, ignored
rx(mmac(snm(GLOBAL)), PMAC, ns(PEER, snm(GLOBAL), PEER, PMAC)); emit("notx")                                # not our address
# ping the gateway: not in the cache -> ask first, then the request goes out when the advertisement arrives
emit("ping6", H(GW), 7, 1, 20)
tx(mmac(snm(GW)), icmp(GLOBAL, snm(GW), 135, bytes(4) + GW + b"\x01\x01" + MAC))
rx(MAC, RMAC, na(GW, GLOBAL, GW, RMAC)); tx(RMAC, echo(GLOBAL, GW, 128, 7, 1, 20))
emit("pingnone"); rx(MAC, RMAC, echo(GW, GLOBAL, 129, 7, 2, 20)); emit("pingnone")                           # a reply with the wrong sequence number
rx(MAC, RMAC, echo(GW, GLOBAL, 129, 7, 1, 20)); emit("pingok")
rx(MAC, RMAC, icmp(GW, GLOBAL, 129, struct.pack(">HH", 7, 1) + bytes(20), hop=64, bad=True)); emit("pingnone")
# somebody pings us: the reply comes from the address that was pinged
rx(MAC, RMAC, echo(GW, GLOBAL, 128, 9, 3, 8)); tx(RMAC, echo(GLOBAL, GW, 129, 9, 3, 8))
rx(MAC, RMAC, echo(GW, LL, 128, 9, 4, 0)); tx(RMAC, echo(LL, GW, 129, 9, 4, 0))
rx(MAC, RMAC, echo(GW, GLOBAL, 128, 9, 5, 4)[:0] + icmp(GW, GLOBAL, 128, struct.pack(">HH", 9, 5) + b"abcd", hop=64, bad=True)); emit("notx")      # a request with a bad checksum
rx(mmac(ALLNODES), RMAC, icmp(GW, ALLNODES, 128, struct.pack(">HH", 9, 6), hop=64)); emit("notx")             # multicast echo requests are not answered
emit("rx", H(eth(MAC, RMAC, bytes([0x50]) + echo(GW, GLOBAL, 128, 9, 7, 2)[1:]))); emit("notx")   # IP version 5
MCAST = ipaddress.IPv6Address("ff02::5").packed
rx(MAC, RMAC, icmp(MCAST, GLOBAL, 128, struct.pack(">HH", 9, 8), hop=64)); emit("notx")                          # a multicast source address is never valid
STRANGER = ipaddress.IPv6Address("fec0::99").packed
rx(MAC, PMAC, na(STRANGER, GLOBAL, STRANGER, PMAC)); emit("ping6", H(STRANGER), 11, 1, 0)                         # an unsolicited advertisement is not cached: the stack still has to ask
tx(mmac(snm(STRANGER)), icmp(GLOBAL, snm(STRANGER), 135, bytes(4) + STRANGER + b"\x01\x01" + MAC))
# off-link: through the router (its address came from the advertisement)
emit("ping6", H(FAR), 8, 1, 4); tx(RMAC, echo(GLOBAL, FAR, 128, 8, 1, 4))
# UDP
emit("udpopen", 5000)
emit("udpsend", H(GW), 53, b"query".hex()); tx(RMAC, udp(GLOBAL, GW, 5000, 53, b"query"))
rx(MAC, RMAC, udp(GW, GLOBAL, 53, 5000, b"answer")); emit("udprecv", H(GW), 53, b"answer".hex()); emit("udpnone")
rx(MAC, RMAC, udp(GW, GLOBAL, 53, 5000, b"no checksum", zero=True)); emit("udpnone")                          # a zero UDP checksum is invalid over IPv6
rx(MAC, RMAC, udp(GW, GLOBAL, 53, 5000, b"bad checksum", bad=True)); emit("udpnone")
def zero_csum_payload():                                                                                         # a payload whose true checksum is 0
    h0 = struct.pack(">HHHH", 53, 5000, 12, 0) + struct.pack(">HH", 0, 0x7a7a); sum0 = (~csum(GW, GLOBAL, 17, h0)) & 0xFFFF
    w = (0xFFFF - sum0) & 0xFFFF; h = struct.pack(">HHHH", 53, 5000, 12, 0) + struct.pack(">HH", w, 0x7a7a); assert csum(GW, GLOBAL, 17, h) == 0, (w, sum0); return h
rx(MAC, RMAC, ip6(GW, GLOBAL, 17, zero_csum_payload())); emit("udpnone")                                       # the sum "verifies" with the field at 0, but zero means "no checksum": refused
rx(MAC, RMAC, udp(GW, GLOBAL, 53, 6000, b"closed port")); emit("udpnone")
rx(MAC, RMAC, udp(GW, GLOBAL, 53, 5000, b"")); emit("udprecv", H(GW), 53, "")                                 # an empty datagram is still a datagram
rx(MAC, RMAC, ip6(GW, GLOBAL, 0, b"\x11\x00" + bytes(6) + bytes(8))); emit("udpnone")                          # an extension header (hop-by-hop) is not supported: dropped
rx(MAC, RMAC, ip6(GW, GLOBAL, 17, bytes(10))[:30]); emit("udpnone")                                            # truncated
emit("stat", "bad_checksum", 4); emit("stat", "ns_in", 2); emit("stat", "na_in", 1)
rx(MAC, RMAC, ra(lifetime=0)); emit("ping6", H(FAR), 8, 9, 4); emit("notx")                                         # the router withdraws itself: nothing can be sent off-link
rx(MAC, RMAC, ra())
# ---- TCP over IPv6: connect, exchange data, close; and a refusal for a closed port ----
def tcp(src, dst, sp, dp, seq, ack, flags, win, data=b"", mss=False, bad=False):
    opts = b"\x02\x04\x05\xb4" if mss else b""; hlen = 20 + len(opts)
    h = struct.pack(">HHIIBBHHH", sp, dp, seq, ack, (hlen // 4) << 4, flags, win, 0, 0) + opts + data
    c = csum(src, dst, 6, h) ^ (1 if bad else 0); return ip6(src, dst, 6, h[:16] + struct.pack(">H", c) + h[18:])
SYN, ACK_, PSH, FIN, RST = 2, 0x10, 8, 1, 4
iss = ((0x1000 + 64000) ^ (1000 * 250)) & 0xFFFFFFFF; S0 = 0x01020304; LP = 49152
emit("tcpconnect", H(GW), 80)
tx(RMAC, tcp(GLOBAL, GW, LP, 80, iss, 0, SYN, 4096, mss=True))
emit("tcpstate", "SYN_SENT")
rx(MAC, RMAC, tcp(GW, GLOBAL, 80, LP, S0, iss + 1, SYN | ACK_, 8192, mss=True, bad=True)); emit("tcpstate", "SYN_SENT"); emit("notx")        # a bad checksum is ignored
rx(MAC, RMAC, tcp(GW, GLOBAL, 80, LP, S0, iss + 99, SYN | ACK_, 8192, mss=True)); tx(RMAC, tcp(GLOBAL, GW, LP, 80, iss + 99, 0, RST, 0)); emit("tcpstate", "SYN_SENT")   # an acknowledgement of something we never sent: reset
rx(MAC, RMAC, tcp(GW, GLOBAL, 80, LP, S0, iss + 1, SYN | ACK_, 8192, mss=True)); tx(RMAC, tcp(GLOBAL, GW, LP, 80, iss + 1, S0 + 1, ACK_, 4096)); emit("tcpstate", "ESTABLISHED")
emit("tcpwrite", b"hello".hex()); tx(RMAC, tcp(GLOBAL, GW, LP, 80, iss + 1, S0 + 1, ACK_ | PSH, 4096, b"hello"))
rx(MAC, RMAC, tcp(GW, GLOBAL, 80, LP, S0 + 1, iss + 6, ACK_ | PSH, 8192, b"world")); tx(RMAC, tcp(GLOBAL, GW, LP, 80, iss + 6, S0 + 6, ACK_, 4096 - 5))
emit("tcpread", b"world".hex())
rx(MAC, RMAC, tcp(GW, GLOBAL, 80, LP, S0 + 1, iss + 6, ACK_ | PSH, 8192, b"old data"))                                                   # a duplicate of data we already have: re-acknowledged, not delivered twice
tx(RMAC, tcp(GLOBAL, GW, LP, 80, iss + 6, S0 + 6, ACK_, 4096)); emit("tcpnone")
rx(MAC, PMAC, tcp(PEER, GLOBAL, 80, LP, 777, iss + 6, ACK_, 100)); tx(PMAC, tcp(GLOBAL, PEER, LP, 80, iss + 6, 0, RST, 0)); emit("tcpstate", "ESTABLISHED")   # the same ports from another host are not our connection
emit("tcplisten", 8080); iss2 = ((0x1000 + 2 * 64000) ^ (1000 * 250)) & 0xFFFFFFFF
rx(MAC, PMAC, tcp(PEER, GLOBAL, 5555, 8080, 7000, 0, SYN, 8192, mss=True)); tx(PMAC, tcp(GLOBAL, PEER, 8080, 5555, iss2, 7001, SYN | ACK_, 4096, mss=True)); emit("lstate", "SYN_RECEIVED")
rx(MAC, PMAC, tcp(PEER, GLOBAL, 5555, 8080, 7001, iss2 + 1, ACK_, 8192)); emit("lstate", "ESTABLISHED")
rx(MAC, PMAC, tcp(PEER, GLOBAL, 5555, 8080, 7001, iss2 + 1, ACK_ | PSH, 8192, b"hi there")); tx(PMAC, tcp(GLOBAL, PEER, 8080, 5555, iss2 + 1, 7009, ACK_, 4096 - 8)); emit("lread", b"hi there".hex())
emit("tcpclose"); tx(RMAC, tcp(GLOBAL, GW, LP, 80, iss + 6, S0 + 6, FIN | ACK_, 4096)); emit("tcpstate", "FIN_WAIT_1")
rx(MAC, RMAC, tcp(GW, GLOBAL, 80, LP, S0 + 6, iss + 7, ACK_ | FIN, 8192)); tx(RMAC, tcp(GLOBAL, GW, LP, 80, iss + 7, S0 + 7, ACK_, 4096)); emit("tcpstate", "TIME_WAIT")
rx(MAC, RMAC, tcp(GW, GLOBAL, 9999, LP + 1, 500, 0, SYN, 8192)); tx(RMAC, tcp(GLOBAL, GW, LP + 1, 9999, 0, 501, RST | ACK_, 0))           # a SYN to a port nobody listens on: refused
# the router's lifetime ends: the address and the router are forgotten (and nothing can be sent off-link)
emit("time", 1000 + 1800 * 1000 + 5)
tx(mmac(ALLROUTERS), icmp(LL, ALLROUTERS, 133, bytes(4) + b"\x01\x01" + MAC))                              # it asks for a router again
tx(mmac(snm(STRANGER)), icmp(LL, snm(STRANGER), 135, bytes(4) + STRANGER + b"\x01\x01" + MAC))   # and asks again for the neighbour whose reply never came (from its link-local address now)
emit("ping6", H(FAR), 8, 2, 4); emit("notx")
out.close()
