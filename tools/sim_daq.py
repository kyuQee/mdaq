#!/usr/bin/env python3
"""
FPGA-accurate UDP DAQ simulator for mdaq.
Implements the exact wire format of fpga_udp_tx / fpga_udp_rx / udp_data_bridge:
  - Bytes 0..1  : >H big-endian 16-bit packet sequence number
  - Bytes 2..N  : <I little-endian 32-bit words; 64-bit frames sent as (hi32, lo32)
  - DTYPE 0x0   : 48-bit counter + 7-bit ch_id + csum5
  - DTYPE 0x1   : IEEE-754 float32 efficiency (0..100) + u16 metric (0..256) + 7-bit ch_id + csum5
  - DTYPE 0x8   : half bit (0=0..39, 1=40..79) + 40-bit UP/DOWN bitmap + csum19
  - DTYPE 0xF   : dummy flush constant 0xF000_0000_0000_000F
  - Host -> FPGA: >H seq + N * <I opcodes (0x08000000 TOP, 0x08800000 BOT, 0x00000000 FLUSH)
"""
import argparse
import math
import random
import socket
import struct
import time

CHANNELS_PER_DAQ = 80
DUMMY_FLUSH_WORD = 0xF000_0000_0000_000F

CMD_OPCODE_CHECK = 0x08
CMD_OPCODE_FLUSH = 0x00


def csum5(word64: int) -> int:
    x = word64 >> 5
    acc = 0
    for _ in range(12):
        acc ^= (x & 0x1F)
        x >>= 5
    return acc


def csum19(word64: int) -> int:
    return ((word64 >> 19) ^ (word64 >> 38) ^ (word64 >> 57)) & 0x7FFFF


def pack_word64(word64: int) -> bytes:
    """Split 64-bit frame into hi32 then lo32, each little-endian (<II)."""
    hi32 = (word64 >> 32) & 0xFFFFFFFF
    lo32 = word64 & 0xFFFFFFFF
    return struct.pack("<II", hi32, lo32)


def build_counter_frame(counter_48bit: int, ch_id: int) -> int:
    body = (
        (0x0 << 60)
        | ((counter_48bit & 0xFFFF_FFFF_FFFF) << 12)
        | ((ch_id & 0x7F) << 5)
    )
    return body | csum5(body)


def build_metrics_frame(efficiency: float, metric_u16: int, ch_id: int) -> int:
    eff_u32 = struct.unpack(">I", struct.pack(">f", efficiency))[0]
    body = (
        (0x1 << 60)
        | ((eff_u32 & 0xFFFFFFFF) << 28)
        | ((metric_u16 & 0xFFFF) << 12)
        | ((ch_id & 0x7F) << 5)
    )
    return body | csum5(body)


def build_status_frame(half: int, bitmap_40bit: int) -> int:
    body = (
        (0x8 << 60)
        | ((half & 0x1) << 59)
        | ((bitmap_40bit & 0xFF_FFFF_FFFF) << 19)
    )
    return body | csum19(body)


class SimulatedFpgaDaq:
    def __init__(self, daq_idx: int, target_host: str, target_port: int):
        self.daq_idx = daq_idx
        self.target = (target_host, target_port)
        self.tx_seq = 0
        self.counters = [0x1000 + 100 * ch for ch in range(CHANNELS_PER_DAQ)]

        # 80-bit UP/DOWN channel bitmap (mark a couple of channels DOWN per DAQ)
        self.bmp_top = (1 << 40) - 1
        self.bmp_bot = (1 << 40) - 1
        if daq_idx == 0:
            self.bmp_top &= ~(1 << 12)
            self.bmp_bot &= ~(1 << 2)   # ch 42 DOWN (matches MicroBlaze demo!)
        elif daq_idx == 1:
            self.bmp_top &= ~(1 << 3)
            self.bmp_top &= ~(1 << 19)
        elif daq_idx == 2:
            self.bmp_bot &= ~(1 << 22)

        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.setblocking(False)
        try:
            self.sock.bind((f"127.0.0.{daq_idx + 2}", 0))
        except OSError:
            self.sock.bind(("127.0.0.1", 0))
        self.local_addr = self.sock.getsockname()

    def send_frames(self, words64: list[int]):
        if not words64:
            return
        payload = bytearray(struct.pack(">H", self.tx_seq & 0xFFFF))
        self.tx_seq = (self.tx_seq + 1) & 0xFFFF
        for w in words64:
            payload.extend(pack_word64(w))
        self.sock.sendto(bytes(payload), self.target)

    def poll_commands(self):
        while True:
            try:
                data, addr = self.sock.recvfrom(2048)
            except (BlockingIOError, ConnectionResetError):
                return
            except OSError as exc:
                if getattr(exc, "winerror", None) == 10054:
                    return
                raise
            if len(data) < 6 or ((len(data) - 2) % 4 != 0):
                continue

            (rx_seq,) = struct.unpack_from(">H", data, 0)
            cmds = [
                struct.unpack_from("<I", data, off)[0]
                for off in range(2, len(data), 4)
            ]

            reply_frames = []
            want_flush = False
            for cmd in cmds:
                opcode = (cmd >> 24) & 0xFF
                if opcode == CMD_OPCODE_CHECK:
                    half = (cmd >> 23) & 0x1
                    reply_frames.append(
                        build_status_frame(half, self.bmp_bot if half else self.bmp_top)
                    )
                elif opcode == CMD_OPCODE_FLUSH:
                    want_flush = True

            if want_flush:
                reply_frames.append(DUMMY_FLUSH_WORD)

            if reply_frames:
                self.send_frames(reply_frames)
                print(
                    f"[DAQ {self.daq_idx + 1} {self.local_addr[0]}:{self.local_addr[1]}] "
                    f"RX cmd seq={rx_seq} cmds={[hex(c) for c in cmds]} -> sent {len(reply_frames)} frame(s)"
                )


def main():
    parser = argparse.ArgumentParser(description="FPGA-accurate UDP DAQ simulator for mdaq")
    parser.add_argument("--host", default="127.0.0.1", help="Target host IP (default: 127.0.0.1)")
    parser.add_argument("--port", type=int, default=5000, help="Target host UDP port (default: 5000)")
    parser.add_argument("--daqs", type=int, default=3, help="Number of simulated DAQs (default: 3)")
    parser.add_argument("--interval", type=float, default=0.12, help="Seconds per burst (default: 0.12)")
    args = parser.parse_args()

    daqs = [SimulatedFpgaDaq(i, args.host, args.port) for i in range(args.daqs)]
    print(
        f"Streaming FPGA protocol (0x0 counter, 0x1 metrics, 0x8 status, 0xF flush) "
        f"from {len(daqs)} DAQ(s) -> {args.host}:{args.port}"
    )

    tick = 0
    try:
        while True:
            for daq in daqs:
                daq.poll_commands()
                frames = []

                # Periodic status frames (both halves)
                if tick % 10 == 0:
                    frames.append(build_status_frame(0, daq.bmp_top))
                    frames.append(build_status_frame(1, daq.bmp_bot))

                # 16 channels per burst: counter (0x0) + metrics (0x1)
                start_ch = (tick * 16) % CHANNELS_PER_DAQ
                for offset in range(16):
                    ch = (start_ch + offset) % CHANNELS_PER_DAQ
                    delta = int(20 + 15 * math.sin(tick * 0.2 + ch * 0.3 + daq.daq_idx)) + random.randint(0, 8)
                    daq.counters[ch] += max(1, delta)
                    frames.append(build_counter_frame(daq.counters[ch], ch))

                    eff = max(0.0, min(100.0, 92.0 + 6.5 * math.sin(tick * 0.1 + ch * 0.2)))
                    metric = int(128 + 64 * math.cos(tick * 0.15 + ch * 0.1)) & 0xFF
                    frames.append(build_metrics_frame(eff, metric, ch))

                # Occasional dummy flush frame (host must validate & discard)
                if tick % 7 == 0:
                    frames.append(DUMMY_FLUSH_WORD)

                daq.send_frames(frames)

            tick += 1
            time.sleep(args.interval)
    except KeyboardInterrupt:
        print("\nSimulator stopped.")


if __name__ == "__main__":
    main()
