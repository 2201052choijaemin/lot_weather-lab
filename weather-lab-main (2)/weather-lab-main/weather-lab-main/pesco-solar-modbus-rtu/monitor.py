"""
PESCO Solar Modbus RTU - Real-time Monitoring
==============================================
RP2040 Connect (USB CDC) Modbus RTU Slave를 PC에서 읽어 matplotlib로 실시간 그래프 표시.

사용법:
    .venv\\Scripts\\activate
    python monitor.py
"""

import struct
import time
from collections import deque
from datetime import datetime

import matplotlib.pyplot as plt
from matplotlib.animation import FuncAnimation
from pymodbus.client import ModbusSerialClient
from pymodbus.exceptions import ModbusException

# ============================================================================
# 사용자 설정
# ============================================================================
COM_PORT = "COM12"          # RP2040 USB CDC 포트 (장치관리자에서 확인)
BAUD_RATE = 9600            # 펌웨어 기본값
SLAVE_ID = 1                # Modbus 슬레이브 주소
POLL_INTERVAL_MS = 2000     # 폴링 주기 (ms)
MAX_POINTS = 150            # 그래프 표시 포인트 수 (150 x 2s = 5분)

# ============================================================================
# 데이터 버퍼 (deque)
# ============================================================================
timestamps = deque(maxlen=MAX_POINTS)

# 기상
irradiance = deque(maxlen=MAX_POINTS)   # W/m²
temperature = deque(maxlen=MAX_POINTS)  # °C
humidity = deque(maxlen=MAX_POINTS)     # %

# PV
pv_voltage = deque(maxlen=MAX_POINTS)   # V
pv_current = deque(maxlen=MAX_POINTS)   # A
pv_power = deque(maxlen=MAX_POINTS)     # W
battery_soc = deque(maxlen=MAX_POINTS)  # %

# 인버터
inv_power = deque(maxlen=MAX_POINTS)      # W
inv_daily_wh = deque(maxlen=MAX_POINTS)   # Wh
grid_voltage = deque(maxlen=MAX_POINTS)   # V


def signed16(val):
    """uint16 → signed int16 변환."""
    return struct.unpack(">h", struct.pack(">H", val))[0]


def read_registers(client):
    """3개 레지스터 그룹을 읽어 dict로 반환. 실패 시 None."""
    data = {}

    # 기상 (주소 0, 5개)
    rr = client.read_holding_registers(0, count=5, device_id=SLAVE_ID)
    if rr.isError():
        print(f"[ERR] 기상 레지스터 읽기 실패: {rr}")
        return None
    regs = rr.registers
    data["irradiance"] = regs[0] / 10.0          # W/m²
    data["temperature"] = signed16(regs[1]) / 10.0  # °C
    data["humidity"] = regs[2] / 10.0             # %

    # PV (주소 10, 7개)
    rr = client.read_holding_registers(10, count=7, device_id=SLAVE_ID)
    if rr.isError():
        print(f"[ERR] PV 레지스터 읽기 실패: {rr}")
        return None
    regs = rr.registers
    data["pv_voltage"] = regs[0] / 10.0           # V
    data["pv_current"] = regs[1] / 100.0          # A
    data["pv_power"] = (regs[2] << 16) | regs[3]  # W (32-bit)
    data["battery_soc"] = regs[4] / 10.0          # %

    # 인버터 (주소 20, 8개)
    rr = client.read_holding_registers(20, count=8, device_id=SLAVE_ID)
    if rr.isError():
        print(f"[ERR] 인버터 레지스터 읽기 실패: {rr}")
        return None
    regs = rr.registers
    data["inv_power"] = regs[0]                           # W
    data["inv_daily_wh"] = (regs[1] << 16) | regs[2]     # Wh (32-bit)
    data["grid_voltage"] = regs[5] / 10.0                 # V

    return data


def update(frame):
    """FuncAnimation 콜백: 레지스터 읽기 → deque 추가 → 그래프 갱신."""
    data = read_registers(client)
    if data is None:
        return

    now = datetime.now()
    timestamps.append(now)

    irradiance.append(data["irradiance"])
    temperature.append(data["temperature"])
    humidity.append(data["humidity"])
    pv_voltage.append(data["pv_voltage"])
    pv_current.append(data["pv_current"])
    pv_power.append(data["pv_power"])
    battery_soc.append(data["battery_soc"])
    inv_power.append(data["inv_power"])
    inv_daily_wh.append(data["inv_daily_wh"])
    grid_voltage.append(data["grid_voltage"])

    ts = list(timestamps)

    # --- (1) 기상: 일사량 (좌축), 온도+습도 (우축) ---
    ax1.cla()
    ax1r.cla()
    ax1.plot(ts, list(irradiance), "orange", linewidth=1.5, label="일사량 (W/m²)")
    ax1r.plot(ts, list(temperature), "red", linewidth=1, label="온도 (°C)")
    ax1r.plot(ts, list(humidity), "blue", linewidth=1, linestyle="--", label="습도 (%)")
    ax1.set_ylabel("일사량 (W/m²)", color="orange")
    ax1r.set_ylabel("온도 / 습도")
    ax1.set_title("기상 데이터", fontsize=10, fontweight="bold")
    lines1 = ax1.get_lines() + ax1r.get_lines()
    ax1.legend(lines1, [l.get_label() for l in lines1], loc="upper left", fontsize=7)

    # --- (2) PV 전압/전류 ---
    ax2.cla()
    ax2r.cla()
    ax2.plot(ts, list(pv_voltage), "green", linewidth=1.5, label="PV전압 (V)")
    ax2r.plot(ts, list(pv_current), "purple", linewidth=1, label="PV전류 (A)")
    ax2.set_ylabel("PV 전압 (V)", color="green")
    ax2r.set_ylabel("PV 전류 (A)", color="purple")
    ax2.set_title("PV 전압 / 전류", fontsize=10, fontweight="bold")
    lines2 = ax2.get_lines() + ax2r.get_lines()
    ax2.legend(lines2, [l.get_label() for l in lines2], loc="upper left", fontsize=7)

    # --- (3) PV전력 + 인버터전력 + SOC ---
    ax3.cla()
    ax3r.cla()
    ax3.plot(ts, list(pv_power), "darkorange", linewidth=1.5, label="PV전력 (W)")
    ax3.plot(ts, list(inv_power), "steelblue", linewidth=1.5, label="인버터 (W)")
    ax3r.plot(ts, list(battery_soc), "green", linewidth=1, linestyle="--", label="SOC (%)")
    ax3.set_ylabel("전력 (W)")
    ax3r.set_ylabel("SOC (%)", color="green")
    ax3r.set_ylim(0, 105)
    ax3.set_title("전력 / SOC", fontsize=10, fontweight="bold")
    lines3 = ax3.get_lines() + ax3r.get_lines()
    ax3.legend(lines3, [l.get_label() for l in lines3], loc="upper left", fontsize=7)

    # --- (4) 일일발전량 + 계통전압 ---
    ax4.cla()
    ax4r.cla()
    ax4.plot(ts, list(inv_daily_wh), "teal", linewidth=1.5, label="일일발전 (Wh)")
    ax4r.plot(ts, list(grid_voltage), "crimson", linewidth=1, linestyle="--", label="계통전압 (V)")
    ax4.set_ylabel("일일발전량 (Wh)", color="teal")
    ax4r.set_ylabel("계통전압 (V)", color="crimson")
    ax4.set_title("일일발전량 / 계통전압", fontsize=10, fontweight="bold")
    lines4 = ax4.get_lines() + ax4r.get_lines()
    ax4.legend(lines4, [l.get_label() for l in lines4], loc="upper left", fontsize=7)

    # X축 공통 서식
    for ax in (ax1, ax2, ax3, ax4):
        ax.tick_params(axis="x", rotation=30, labelsize=7)
        ax.xaxis.set_major_formatter(plt.matplotlib.dates.DateFormatter("%H:%M:%S"))
        ax.grid(True, alpha=0.3)

    fig.suptitle(
        f"PESCO Solar Monitor — {now:%Y-%m-%d %H:%M:%S}",
        fontsize=11,
        fontweight="bold",
    )


# ============================================================================
# 메인
# ============================================================================
if __name__ == "__main__":
    # 한글 폰트 설정 (Windows)
    plt.rcParams["font.family"] = "Malgun Gothic"
    plt.rcParams["axes.unicode_minus"] = False

    print(f"Modbus RTU 연결: {COM_PORT} @ {BAUD_RATE}bps, Slave={SLAVE_ID}")

    client = ModbusSerialClient(
        port=COM_PORT,
        baudrate=BAUD_RATE,
        parity="N",
        stopbits=1,
        bytesize=8,
        timeout=2,
    )

    if not client.connect():
        print(f"[FATAL] {COM_PORT} 연결 실패. 포트를 확인하세요.")
        raise SystemExit(1)

    print("연결 성공. 모니터링 시작...")

    # matplotlib figure 구성
    fig, ((ax1, ax2), (ax3, ax4)) = plt.subplots(2, 2, figsize=(14, 8))
    fig.subplots_adjust(hspace=0.45, wspace=0.40)

    ax1r = ax1.twinx()
    ax2r = ax2.twinx()
    ax3r = ax3.twinx()
    ax4r = ax4.twinx()

    ani = FuncAnimation(fig, update, interval=POLL_INTERVAL_MS, cache_frame_data=False)

    try:
        plt.show()
    except KeyboardInterrupt:
        pass
    finally:
        client.close()
        print("연결 종료.")
