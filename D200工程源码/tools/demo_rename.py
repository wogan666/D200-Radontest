#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""氡气检测工装 0x8B 蓝牙改名演示脚本。

两种玩法：
  1) 离线模拟（不用连设备，看完整收发过程）：
         python demo_rename.py --sim --name RD-200A
  2) 接真机改名（USB CDC 虚拟串口，Windows 一般是 COMx）：
         python demo_rename.py --port COM7 --name RD-200A
     只读当前名字：python demo_rename.py --port COM7

帧格式：AA | CMD | STATUS | LEN | DATA | CHK
        0x8B 读名字：LEN=0
        0x8B 写名字：DATA = 1~18 字节可打印 ASCII
需要 pyserial（真机模式）：pip install pyserial
"""
import argparse
import sys
import time

FRAME_HEAD = 0xAA
CMD_BLE_NAME = 0x8B
NAME_MAX = 18
NAME_DEF = "D200-BLE"
ST_OK, ST_BAD_PARAM, ST_UNSUPPORTED = 0x00, 0x01, 0x02


def chk(payload: bytes) -> int:
    """CHK = 0x100 - (CMD+STATUS+LEN+DATA 求和)，帧头 AA 不参与"""
    return (0x100 - (sum(payload) & 0xFF)) & 0xFF


def build(cmd: int, st: int = 0x00, data: bytes = b"") -> bytes:
    body = bytes([cmd, st, len(data)]) + data
    return bytes([FRAME_HEAD]) + body + bytes([chk(body)])


def hexs(b: bytes) -> str:
    return " ".join(f"{x:02X}" for x in b)


def ascii_of(b: bytes) -> str:
    """把 DATA 段按 ASCII 显示；非可打印字节打点"""
    return "".join(chr(x) if 0x20 <= x <= 0x7E else "." for x in b)


def explain(f: bytes) -> str:
    """逐段拆解一帧，DATA 段同时给出 ASCII"""
    cmd, st, ln = f[1], f[2], f[3]
    data = f[4:4 + ln]
    parts = ["AA(帧头)", f"{cmd:02X}(命令)", f"{st:02X}(状态)", f"{ln:02X}(长度)"]
    parts.append(f'DATA="{ascii_of(data)}"' if ln else "DATA=(空)")
    parts.append(f"{f[-1]:02X}(校验)")
    return " | ".join(parts)


def show_frame(tag: str, f: bytes) -> None:
    print(f"  {tag}  {hexs(f)}")
    print(f"        {explain(f)}")


def check_frame(f: bytes) -> bool:
    return len(f) >= 5 and f[0] == FRAME_HEAD and sum(f[1:]) & 0xFF == 0


def parse_frame(f: bytes):
    """返回 (cmd, status, data)；0x8B 应答与通用骨架一致"""
    return f[1], f[2], f[4:4 + f[3]]


# ---------------------------------------------------------------------------
# 设备侧行为模拟（与固件 APP/proto.c 的 0x8B 分支一致）
# ---------------------------------------------------------------------------
class FakeDevice:
    def __init__(self, name: str = NAME_DEF):
        self.name = name

    def on_frame(self, f: bytes) -> bytes:
        assert check_frame(f), "坏帧：固件会静默丢弃"
        cmd, _st, data = parse_frame(f)
        if cmd != CMD_BLE_NAME:
            return build(cmd, ST_UNSUPPORTED)
        if len(data) == 0:                                  # 读名字
            return build(cmd, ST_OK, self.name.encode())
        if all(0x20 <= b <= 0x7E for b in data):            # 写名字
            if 1 <= len(data) <= NAME_MAX:
                self.name = data.decode()
                return build(cmd, ST_OK, self.name.encode())
            return build(cmd, ST_BAD_PARAM, self.name.encode())   # 超长：回显现名
        return build(cmd, ST_UNSUPPORTED)                    # 不像名字：按不支持


def show(title: str) -> None:
    print(f"\n{'=' * 66}\n{title}\n{'=' * 66}")


def sim(name_arg: str) -> int:
    dev = FakeDevice()
    show("0x8B 蓝牙改名 · 离线模拟（模拟设备侧行为）")

    print(f"\n[上电] 从 Flash 读到名字: {dev.name}")
    print("       手机扫描到的广播名 = " + dev.name)

    print("\n--- 第 1 步：先读一下当前名字 ---")
    f = build(CMD_BLE_NAME)
    show_frame("下发", f)
    r = dev.on_frame(f)
    show_frame("应答", r)
    print(f"        -> 名字 = {parse_frame(r)[2].decode()}")

    print(f"\n--- 第 2 步：写新名字 '{name_arg}' ---")
    payload = name_arg.encode()
    if not (1 <= len(payload) <= NAME_MAX):
        print(f"  长度 {len(payload)} 不合法（限 1~{NAME_MAX} 字节）")
        return 1
    f = build(CMD_BLE_NAME, 0x00, payload)
    show_frame("下发", f)
    r = dev.on_frame(f)
    cmd, st, data = parse_frame(r)
    show_frame("应答", r)
    print(f"        -> STATUS={st:02X} 回显 = {data.decode()}")
    if st != ST_OK:
        return 1

    print("\n--- 第 3 步：设备主动断连后重新扫描 ---")
    print(f"  广播名已变为: {dev.name}")
    print("  固件在应答发出后约 0.5s 主动断开 BLE 并重开广播，重扫即可见新名字（MAC 不变）")

    print("\n--- 换个角度：几种非法输入会得到什么 ---")
    for bad, why in ((b"A" * 19, "超长 19 字节"),
                     (b"RD\x00200", "含 0x00 不可打印"),
                     (b"", "LEN=0（这是读名字，不是写）")):
        f = build(CMD_BLE_NAME, 0x00, bad)
        r = dev.on_frame(f)
        _c, st, data = parse_frame(r)
        extra = f' 回显="{ascii_of(data)}"' if data else ""
        print(f"  {why:<18} DATA=\"{ascii_of(bad)}\" {hexs(bad):<40} -> STATUS={st:02X}{extra}")
    return 0


def real(port: str, name_arg: str, timeout: float) -> int:
    try:
        import serial
    except ImportError:
        print("真机模式需要 pyserial：pip install pyserial")
        return 2

    ser = serial.Serial(port, 115200, timeout=timeout)
    time.sleep(0.2)
    ser.reset_input_buffer()

    def xfer(f: bytes) -> bytes:
        show_frame("下发", f)
        ser.write(f)
        t0 = time.time()
        buf = b""
        while time.time() - t0 < timeout:
            chunk = ser.read(64)
            if chunk:
                buf += chunk
                i = buf.find(bytes([FRAME_HEAD]))
                if i >= 0 and len(buf) - i >= 4:
                    need = 4 + buf[i + 3] + 1
                    if len(buf) - i >= need:
                        return buf[i:i + need]
        return b""

    show(f"0x8B 蓝牙改名 · 真机（{port}）")

    print("\n--- 读当前名字 ---")
    r = xfer(build(CMD_BLE_NAME))
    if not r:
        print("  超时：没收到应答。先确认口选对、设备已被上位机连上、固件是含 0x8B 的版本")
        ser.close()
        return 1
    show_frame("应答", r)
    print(f"        -> 名字 = {parse_frame(r)[2].decode(errors='replace')}")
    if not name_arg:
        ser.close()
        return 0

    print(f"\n--- 写新名字 '{name_arg}' ---")
    r = xfer(build(CMD_BLE_NAME, 0x00, name_arg.encode()))
    if not r:
        print("  超时：没收到应答")
        ser.close()
        return 1
    _c, st, data = parse_frame(r)
    show_frame("应答", r)
    print(f"        -> STATUS={st:02X} 回显 = {data.decode(errors='replace')}")

    if st == ST_OK:
        print("\n  写入成功，已存 Flash。名字有变化时，固件会在应答发出后约 0.5s 主动断连重开广播；")
        print("  手机端建议：等断连事件（或 1s 后自行断开）-> 重新扫描 -> 按新名字或 MAC 连接。")
    ser.close()
    return 0 if st == ST_OK else 1


def main() -> int:
    ap = argparse.ArgumentParser(description="0x8B 蓝牙改名演示")
    ap.add_argument("--sim", action="store_true", help="离线模拟（不连设备）")
    ap.add_argument("--port", help="真机串口，如 COM7 或 /dev/ttyACM0")
    ap.add_argument("--name", default="", help="要写入的新名字（1~18 字节可打印 ASCII）")
    ap.add_argument("--timeout", type=float, default=0.6, help="单条命令等待秒数")
    a = ap.parse_args()

    if a.sim or not a.port:
        return sim(a.name or "RD-200A")
    return real(a.port, a.name, a.timeout)


if __name__ == "__main__":
    sys.exit(main())
