# PESCO Solar Modbus RTU Emulator - Final

## 1. 프로젝트 개요

Arduino Nano RP2040 Connect를 이용하여 태양광 발전 시스템의 3개 장치(기상스테이션, 태양광 발전기, 인버터 전력량계)를 Modbus RTU 프로토콜로 에뮬레이션하는 프로젝트.

NTP를 통해 실시간 시각을 동기화하고, 시간대에 따른 현실적인 센서값과 발전량 데이터를 자동으로 생성한다.

### 필요 라이브러리

| 라이브러리 | 용도 |
|-----------|------|
| WiFiNINA | WiFi 연결 (내장 u-blox NINA-W102) |
| NTPClient (Fabrice Weinberg) | NTP 시각 동기화 |
| math.h | 삼각함수 (시뮬레이션 계산) |

### 파일 구성

```
pesco-solar-modbus-rtu/
  +-- pesco-solar-modbus-rtu.ino   // 메인 소스 코드
  +-- project-concept.md           // 프로젝트 컨셉 원본
  +-- project.md                   // 초기 문서
  +-- project-final.md             // 본 문서 (최종)
```

---

## 2. 동작 모드

`#define USB_SERIAL_MODE` 값 하나로 두 가지 모드를 전환한다.

```mermaid
block-beta
  columns 3

  block:header:3
    title["USB_SERIAL_MODE 설정에 따른 동작 모드"]
  end

  block:usb_mode:1
    columns 1
    usb_title["USB 테스트 모드"]
    usb_define["#define USB_SERIAL_MODE true"]
    usb_port["Modbus: Serial (USB CDC)"]
    usb_debug["디버그: OFF"]
    usb_gap["프레임 갭: 10ms"]
    usb_hw["추가 장비: 없음"]
  end

  space

  block:rs485_mode:1
    columns 1
    rs485_title["RS485 운영 모드"]
    rs485_define["#define USB_SERIAL_MODE false"]
    rs485_port["Modbus: Serial1 (D0/D1)"]
    rs485_debug["디버그: Serial (USB)"]
    rs485_gap["프레임 갭: 4ms"]
    rs485_hw["추가 장비: RS485 트랜시버"]
  end

  style usb_title fill:#4CAF50,color:#fff
  style rs485_title fill:#2196F3,color:#fff
```

| 항목 | USB 테스트 모드 (`true`) | RS485 운영 모드 (`false`) |
|------|------------------------|--------------------------|
| Modbus 포트 | `Serial` (USB CDC) | `Serial1` (D0/D1 HW UART) |
| 디버그 출력 | OFF (USB를 Modbus로 사용) | ON (USB Serial 모니터) |
| 프레임 갭 | 10ms (USB 패킷 특성) | 4ms (9600baud 3.5char) |
| RS485 핀 제어 | 미사용 | DE/RE 핀 제어 |
| 추가 장비 | 없음 (USB 케이블만) | RS485 트랜시버 필요 |

---

## 3. 시스템 구성도

### 3-1. USB 테스트 모드

```mermaid
graph LR
    subgraph PC["PC (Windows)"]
        MP["Modbus Poll<br/>COM 포트 연결"]
    end

    subgraph RP2040["RP2040 Connect"]
        USB_CDC["Serial (USB CDC)<br/>Modbus RTU Slave"]
        WIFI["WiFiNINA"]
        SIM["시뮬레이션 엔진"]
        REG["Holding Registers<br/>50개"]
    end

    subgraph NTP_SRV["인터넷"]
        NTP["pool.ntp.org"]
    end

    MP <-->|"USB 케이블<br/>9600 8N1 RTU"| USB_CDC
    WIFI <-->|"WiFi / NTP"| NTP
    SIM -->|"10초마다 갱신"| REG
    USB_CDC <-->|"FC03/04 읽기<br/>FC06/10 쓰기"| REG

    style MP fill:#FF9800,color:#fff
    style USB_CDC fill:#4CAF50,color:#fff
    style SIM fill:#9C27B0,color:#fff
    style REG fill:#2196F3,color:#fff
```

### 3-2. RS485 운영 모드

```mermaid
graph LR
    subgraph PC["PC (Windows)"]
        MP["Modbus Poll"]
        SM["시리얼 모니터<br/>(디버그)"]
    end

    subgraph CONV["변환기"]
        RS485_PC["USB-to-RS485<br/>어댑터"]
    end

    subgraph RP2040["RP2040 Connect"]
        USB_DBG["Serial (USB)<br/>디버그 115200"]
        UART["Serial1 (D0/D1)<br/>Modbus RTU"]
        DE_RE["D2 → DE/RE"]
        WIFI["WiFiNINA"]
        SIM["시뮬레이션 엔진"]
        REG["Holding Registers"]
    end

    subgraph RS485_IC["RS485"]
        MAX485["MAX485<br/>트랜시버"]
    end

    SM <-->|"USB"| USB_DBG
    MP <-->|"COM 포트"| RS485_PC
    RS485_PC <-->|"A/B 버스"| MAX485
    MAX485 <-->|"TTL"| UART
    DE_RE -->|"방향제어"| MAX485
    WIFI <-->|"WiFi/NTP"| NTP_EXT["pool.ntp.org"]
    SIM -->|"10초 갱신"| REG
    UART <-->|"FC03/06"| REG

    style MP fill:#FF9800,color:#fff
    style SM fill:#607D8B,color:#fff
    style USB_DBG fill:#607D8B,color:#fff
    style UART fill:#4CAF50,color:#fff
    style SIM fill:#9C27B0,color:#fff
    style REG fill:#2196F3,color:#fff
```

---

## 4. 에뮬레이션 디바이스

```mermaid
graph TB
    subgraph EMUL["에뮬레이션 디바이스 3종"]
        direction LR
        subgraph WS["1. 기상스테이션"]
            IRR["일사량 W/m2"]
            TEMP["온도 C"]
            HUM["습도 %"]
            WIND["풍속 m/s"]
        end
        subgraph PV["2. 태양광 발전"]
            PVV["PV 전압 V"]
            PVI["PV 전류 A"]
            PVP["PV 전력 W"]
            SOC["배터리 SOC %"]
        end
        subgraph INV["3. 인버터 전력량계"]
            INVP["출력전력 W"]
            DAILY["일일발전량 Wh"]
            TOTAL["누적발전량 kWh"]
            GRID["계통전압/주파수"]
        end
    end

    NTP_TIME["NTP 현재시각"] --> SIM_ENGINE["시뮬레이션 엔진<br/>시간 기반 계산"]
    SIM_ENGINE --> WS
    SIM_ENGINE --> PV
    SIM_ENGINE --> INV

    WS --> REG_0["레지스터 0-4"]
    PV --> REG_10["레지스터 10-16"]
    INV --> REG_20["레지스터 20-27"]

    style NTP_TIME fill:#00BCD4,color:#fff
    style SIM_ENGINE fill:#9C27B0,color:#fff
    style WS fill:#4CAF50,color:#fff
    style PV fill:#FF9800,color:#fff
    style INV fill:#F44336,color:#fff
```

| 디바이스 | 항목 | 시뮬레이션 방식 |
|---------|------|---------------|
| 기상스테이션 | 일사량 | 서울 기준 일출/일몰 사인 곡선, 계절별 일조시간 (하지 14.5h, 동지 9.5h) |
| | 온도 | 05:30 최저, 14:30 최고, 야간 선형 냉각 |
| | 습도 | 온도와 역상관, 새벽/야간 높음 |
| | 풍속 | 기본 2m/s + 랜덤 변동 |
| 태양광 발전 | PV 전압 | VMP(40V) 기준, 일사량 비율에 따라 85~100% |
| | PV 전류 | IMP(10.4A) x 일사량 비율 |
| | PV 전력 | 전압 x 전류, 정격(5kW) 상한 |
| | 배터리 SOC | 주간 충전(전류 적산), 야간 방전(2%/h), 범위 10~100% |
| 인버터 | 출력전력 | PV 전력 x 인버터 효율(95%) |
| | 발전량 | 출력전력 시간 적산 (일일: 자정 리셋, 누적: 계속 증가) |
| | 계통 | 공칭 220V / 60Hz + 랜덤 변동 |

---

## 5. Modbus 레지스터 맵

모든 값은 16비트 unsigned integer. 음수는 2의 보수, 소수점은 스케일 팩터 적용.

```mermaid
block-beta
  columns 4

  block:weather:1
    columns 1
    w_title["기상스테이션<br/>주소 0-4"]
    w0["0: 일사량 (x10)"]
    w1["1: 온도 (x10, signed)"]
    w2["2: 습도 (x10)"]
    w3["3: 풍속 (x10)"]
    w4["4: 기상상태"]
  end

  block:solar:1
    columns 1
    s_title["태양광 발전<br/>주소 10-16"]
    s10["10: PV전압 (x10)"]
    s11["11: PV전류 (x100)"]
    s12["12-13: PV전력 (32bit)"]
    s14["14: SOC (x10)"]
    s15["15: 배터리전압 (x10)"]
    s16["16: PV상태"]
  end

  block:inverter:1
    columns 1
    i_title["인버터 전력량계<br/>주소 20-27"]
    i20["20: 출력전력 (W)"]
    i21["21-22: 일일발전량 (32bit)"]
    i23["23-24: 누적발전량 (32bit)"]
    i25["25: 계통전압 (x10)"]
    i26["26: 계통주파수 (x100)"]
    i27["27: 인버터상태"]
  end

  block:config:1
    columns 1
    c_title["시각 + ODF 설정<br/>주소 30-48"]
    c30["30-35: 년/월/일/시/분/초"]
    c40["40: 갱신주기(초)"]
    c41["41: Slave ID"]
    c42["42: 노이즈 레벨"]
    c43["43-45: 패널/배터리/효율"]
    c46["46-48: UTC/전압/주파수"]
  end

  style w_title fill:#4CAF50,color:#fff
  style s_title fill:#FF9800,color:#fff
  style i_title fill:#F44336,color:#fff
  style c_title fill:#9C27B0,color:#fff
```

### 5-1. 기상스테이션 (주소 0-4) - 읽기 전용

| 주소 | Modbus Addr | 항목 | 단위 | 스케일 |
|------|-------------|------|------|--------|
| 0 | 40001 | 일사량 | W/m2 | x10 |
| 1 | 40002 | 온도 | C | x10 (signed) |
| 2 | 40003 | 습도 | % | x10 |
| 3 | 40004 | 풍속 | m/s | x10 |
| 4 | 40005 | 기상상태 | - | 0=야간, 1=흐림, 2=구름, 3=맑음 |

### 5-2. 태양광 발전 (주소 10-16) - 읽기 전용

| 주소 | Modbus Addr | 항목 | 단위 | 스케일 |
|------|-------------|------|------|--------|
| 10 | 40011 | PV 전압 | V | x10 |
| 11 | 40012 | PV 전류 | A | x100 |
| 12 | 40013 | PV 전력 (상위) | W | 32비트 상위 |
| 13 | 40014 | PV 전력 (하위) | W | 32비트 하위 |
| 14 | 40015 | 배터리 SOC | % | x10 |
| 15 | 40016 | 배터리 전압 | V | x10 |
| 16 | 40017 | PV 상태 | - | 0=정지, 1=충전중, 2=만충전 |

### 5-3. 인버터 전력량계 (주소 20-27) - 읽기 전용

| 주소 | Modbus Addr | 항목 | 단위 | 스케일 |
|------|-------------|------|------|--------|
| 20 | 40021 | 출력전력 | W | x1 |
| 21 | 40022 | 일일발전량 (상위) | Wh | 32비트 상위 |
| 22 | 40023 | 일일발전량 (하위) | Wh | 32비트 하위 |
| 23 | 40024 | 누적발전량 (상위) | kWh | x10, 32비트 상위 |
| 24 | 40025 | 누적발전량 (하위) | kWh | x10, 32비트 하위 |
| 25 | 40026 | 계통전압 | V | x10 |
| 26 | 40027 | 계통주파수 | Hz | x100 |
| 27 | 40028 | 인버터 상태 | - | 0=정지, 1=운전, 2=고장 |

### 5-4. 시각 (주소 30-35) - 읽기 전용

| 주소 | Modbus Addr | 항목 |
|------|-------------|------|
| 30 | 40031 | 연도 |
| 31 | 40032 | 월 (1-12) |
| 32 | 40033 | 일 (1-31) |
| 33 | 40034 | 시 (0-23) |
| 34 | 40035 | 분 (0-59) |
| 35 | 40036 | 초 (0-59) |

### 5-5. ODF 설정 레지스터 (주소 40-48) - 읽기/쓰기 가능

Modbus FC06(단일 쓰기) 또는 FC16(다중 쓰기)으로 런타임 변경 가능.

| 주소 | Modbus Addr | 항목 | 기본값 | 유효범위 | 비고 |
|------|-------------|------|--------|---------|------|
| 40 | 40041 | 갱신주기 | 10 | 1-3600 | 초 단위 |
| 41 | 40042 | Slave ID | 1 | 1-247 | |
| 42 | 40043 | 노이즈 레벨 | 5 | 0-100 | 0=노이즈 없음 |
| 43 | 40044 | 패널 정격출력 | 50 | 1-500 | 100W 단위 (50=5000W) |
| 44 | 40045 | 배터리 용량 | 200 | 10-10000 | Ah |
| 45 | 40046 | 인버터 효율 | 950 | 500-1000 | x1000 (950=0.95) |
| 46 | 40047 | UTC 오프셋 | 9 | -12~14 | 시간 (signed) |
| 47 | 40048 | 공칭 계통전압 | 220 | 100-480 | V |
| 48 | 40049 | 공칭 계통주파수 | 600 | 450-650 | Hz x10 (600=60.0Hz) |

---

## 6. 지원 Modbus Function Code

| FC | 기능 | 대상 레지스터 |
|----|------|-------------|
| 0x03 | Read Holding Registers | 전체 (0-49) |
| 0x04 | Read Input Registers | 전체 (0-49), FC03과 동일 |
| 0x06 | Write Single Register | ODF 설정 (40-49)만 허용 |
| 0x10 | Write Multiple Registers | ODF 설정 (40-49)만 허용 |

### 예외 응답 코드

| 코드 | 의미 | 발생 조건 |
|------|------|---------|
| 0x01 | Illegal Function | 미지원 FC 수신 |
| 0x02 | Illegal Data Address | 범위 초과 또는 쓰기 금지 영역 |
| 0x03 | Illegal Data Value | 요청 수량 범위 초과 |

---

## 7. 소프트웨어 구조

### 7-1. 전체 프로그램 흐름

```mermaid
flowchart TD
    START([전원 ON]) --> MODE{USB_SERIAL_MODE?}

    MODE -->|true| USB_INIT["Serial.begin(9600)<br/>USB CDC 연결 대기"]
    MODE -->|false| RS485_INIT["Serial.begin(115200) 디버그<br/>Serial1.begin(9600) Modbus<br/>RS485 DE/RE 핀 초기화"]

    USB_INIT --> REG_INIT["레지스터 50개 초기화<br/>ODF 기본값 설정"]
    RS485_INIT --> REG_INIT

    REG_INIT --> WIFI["connectWiFi()<br/>WiFi 연결 시도 (최대 20회)"]
    WIFI --> NTP_INIT["NTP timeClient 초기화<br/>시각 동기화"]
    NTP_INIT --> FIRST_DATA["updateSensorData()<br/>초기 센서 데이터 생성"]
    FIRST_DATA --> LOOP_START

    subgraph MAIN_LOOP["Main Loop (무한반복)"]
        LOOP_START["loop() 시작"] --> NTP_UPD["timeClient.update()"]
        NTP_UPD --> TIME_CHK{갱신 주기<br/>경과?}
        TIME_CHK -->|Yes| UPDATE["updateSensorData()"]
        TIME_CHK -->|No| MODBUS_RX
        UPDATE --> MODBUS_RX["MODBUS_PORT 수신 처리"]
        MODBUS_RX --> FRAME_CHK{프레임 갭<br/>감지?}
        FRAME_CHK -->|Yes| PROCESS["processModbusRequest()"]
        FRAME_CHK -->|No| LOOP_START
        PROCESS --> LOOP_START
    end

    style USB_INIT fill:#4CAF50,color:#fff
    style RS485_INIT fill:#2196F3,color:#fff
    style UPDATE fill:#9C27B0,color:#fff
    style PROCESS fill:#FF9800,color:#fff
```

### 7-2. 센서 데이터 갱신 흐름

```mermaid
flowchart TD
    START["updateSensorData()"] --> GET_TIME["NTP에서 현재시각 획득<br/>epoch → 년/월/일/시/분/초"]
    GET_TIME --> DAY_CHK{날짜<br/>변경?}
    DAY_CHK -->|Yes| RESET_DAILY["일일발전량 = 0"]
    DAY_CHK -->|No| CALC_WS
    RESET_DAILY --> CALC_WS

    subgraph WEATHER["1. 기상스테이션 계산"]
        CALC_WS["calcIrradiance(시각, 연중일수)"] --> CALC_TEMP["calcTemperature(시각)"]
        CALC_TEMP --> CALC_HUM["calcHumidity(시각)"]
        CALC_HUM --> CALC_WIND["풍속 = 2.0 + noise"]
    end

    CALC_WIND --> CALC_PV

    subgraph SOLAR["2. 태양광 발전 계산"]
        CALC_PV["PV전압 = VMP x (0.85 + 0.15 x 일사량비율)"]
        CALC_PV --> CALC_PI["PV전류 = IMP x 일사량비율"]
        CALC_PI --> CALC_PP["PV전력 = 전압 x 전류"]
        CALC_PP --> CALC_SOC{"PV전력<br/>> 100W?"}
        CALC_SOC -->|Yes| CHARGE["SOC += 충전량<br/>(상한 100%)"]
        CALC_SOC -->|No| DISCHARGE["SOC -= 2%/h<br/>(하한 10%)"]
    end

    CHARGE --> CALC_INV
    DISCHARGE --> CALC_INV

    subgraph INVERTER["3. 인버터 계산"]
        CALC_INV["인버터출력 = PV전력 x 효율(95%)"]
        CALC_INV --> ACC_ENERGY["일일발전량 += 출력 x 경과시간<br/>누적발전량 += 출력 x 경과시간"]
        ACC_ENERGY --> CALC_GRID["계통전압 = 220V + noise<br/>계통주파수 = 60Hz + noise"]
    end

    CALC_GRID --> WRITE_REG["Holding Registers 갱신<br/>(50개 레지스터)"]
    WRITE_REG --> APPLY_ODF["applyOdfFromRegisters()<br/>ODF 설정값 반영"]
    APPLY_ODF --> DEBUG["debugPrintData()<br/>(RS485 모드만)"]

    style WEATHER fill:#4CAF50,color:#fff
    style SOLAR fill:#FF9800,color:#fff
    style INVERTER fill:#F44336,color:#fff
```

### 7-3. Modbus 요청 처리 흐름

```mermaid
flowchart TD
    START["processModbusRequest()"] --> LEN_CHK{프레임<br/>>= 6바이트?}
    LEN_CHK -->|No| DROP["무시"]
    LEN_CHK -->|Yes| CRC_CHK{"CRC16<br/>검증 통과?"}
    CRC_CHK -->|No| DROP
    CRC_CHK -->|Yes| ID_CHK{"Slave ID<br/>일치?"}
    ID_CHK -->|No| DROP
    ID_CHK -->|Yes| FC_SWITCH{"Function<br/>Code?"}

    FC_SWITCH -->|"0x03<br/>0x04"| READ["handleReadRegisters()<br/>레지스터 읽기"]
    FC_SWITCH -->|"0x06"| WRITE_S["handleWriteSingleRegister()<br/>단일 레지스터 쓰기"]
    FC_SWITCH -->|"0x10"| WRITE_M["handleWriteMultipleRegisters()<br/>다중 레지스터 쓰기"]
    FC_SWITCH -->|"기타"| EXCEPT["sendModbusException()<br/>Illegal Function (0x01)"]

    READ --> ADDR_CHK1{"주소/수량<br/>유효?"}
    ADDR_CHK1 -->|No| EX_ADDR["예외 응답<br/>(0x02/0x03)"]
    ADDR_CHK1 -->|Yes| SEND_DATA["레지스터 데이터<br/>+ CRC 응답 전송"]

    WRITE_S --> ADDR_CHK2{"주소 40-49<br/>범위?"}
    ADDR_CHK2 -->|No| EX_ADDR2["예외 응답<br/>(0x02)"]
    ADDR_CHK2 -->|Yes| DO_WRITE["레지스터 쓰기<br/>+ 에코 응답"]

    WRITE_M --> ADDR_CHK3{"주소 40-49<br/>범위?"}
    ADDR_CHK3 -->|No| EX_ADDR3["예외 응답<br/>(0x02)"]
    ADDR_CHK3 -->|Yes| DO_WRITE_M["다중 레지스터 쓰기<br/>+ 확인 응답"]

    SEND_DATA --> MODBUS_TX["sendModbusResponse()<br/>MODBUS_PORT.write()"]
    DO_WRITE --> MODBUS_TX
    DO_WRITE_M --> MODBUS_TX

    style READ fill:#4CAF50,color:#fff
    style WRITE_S fill:#FF9800,color:#fff
    style WRITE_M fill:#FF9800,color:#fff
    style EXCEPT fill:#F44336,color:#fff
```

### 7-4. 조건부 컴파일 구조

```mermaid
flowchart LR
    DEFINE["#define USB_SERIAL_MODE"] --> COND{"값?"}
    COND -->|true| USB_BLOCK["MODBUS_PORT = Serial<br/>FRAME_GAP_MS = 10<br/>DEBUG_ON = false"]
    COND -->|false| RS485_BLOCK["MODBUS_PORT = Serial1<br/>FRAME_GAP_MS = 4<br/>DEBUG_ON = true"]

    USB_BLOCK --> SETUP_USB["setup(): Serial.begin(9600)<br/>while(!Serial) 대기"]
    RS485_BLOCK --> SETUP_RS["setup(): Serial.begin(115200)<br/>Serial1.begin(9600)<br/>RS485 DE/RE 핀"]

    USB_BLOCK --> SEND_USB["sendModbusResponse():<br/>Serial.write() 직접 전송"]
    RS485_BLOCK --> SEND_RS["sendModbusResponse():<br/>DE HIGH → Serial1.write()<br/>→ flush → DE LOW"]

    USB_BLOCK --> DBG_OFF["debugPrintData():<br/>내용 전부 #if DEBUG_ON 으로 스킵"]
    RS485_BLOCK --> DBG_ON["debugPrintData():<br/>Serial에 센서값 출력"]

    style USB_BLOCK fill:#4CAF50,color:#fff
    style RS485_BLOCK fill:#2196F3,color:#fff
```

---

## 8. 하드웨어 연결

### 8-1. USB 테스트 모드 (추가 장비 없음)

```mermaid
graph LR
    PC["PC<br/>Modbus Poll"] <-->|"USB 케이블"| RP["RP2040 Connect<br/>USB CDC = Modbus RTU"]
    RP -.->|"WiFi"| NTP["pool.ntp.org"]

    style PC fill:#FF9800,color:#fff
    style RP fill:#4CAF50,color:#fff
```

- RP2040을 USB로 PC에 연결 (프로그래밍용 케이블 그대로 사용)
- Arduino IDE 시리얼 모니터는 **반드시 닫기** (COM 포트 충돌 방지)
- 장치관리자에서 COM 포트 번호 확인

### 8-2. RS485 운영 모드

```mermaid
graph LR
    PC_MP["PC<br/>Modbus Poll"] <-->|"COM"| USB_RS["USB-to-RS485<br/>어댑터"]
    PC_DBG["PC<br/>시리얼 모니터"] <-->|"USB"| RP_USB["RP2040<br/>Serial (USB)"]
    USB_RS <-->|"A / B"| MAX["MAX485<br/>트랜시버"]
    MAX <-->|"TTL"| RP_UART["RP2040<br/>Serial1 (D0/D1)"]
    RP_DE["RP2040 D2"] -->|"DE/RE"| MAX

    style PC_MP fill:#FF9800,color:#fff
    style PC_DBG fill:#607D8B,color:#fff
    style MAX fill:#795548,color:#fff
    style RP_UART fill:#4CAF50,color:#fff
```

**핀 배치:**

| RP2040 Connect 핀 | 연결 대상 | 용도 |
|-------------------|----------|------|
| D0 (GPIO0) | MAX485 RO | Modbus 수신 (Serial1 RX) |
| D1 (GPIO1) | MAX485 DI | Modbus 송신 (Serial1 TX) |
| D2 (GPIO2) | MAX485 DE+RE | 송수신 방향 제어 |
| USB | PC | 디버그 시리얼 모니터 (115200) |

---

## 9. 통신 설정

| 항목 | USB 테스트 모드 | RS485 운영 모드 |
|------|---------------|---------------|
| 프로토콜 | Modbus RTU | Modbus RTU |
| 물리계층 | USB CDC | RS485 (Half-Duplex) |
| Slave ID | 1 (ODF 변경 가능) | 1 (ODF 변경 가능) |
| Baud Rate | 9600 bps | 9600 bps |
| Data / Parity / Stop | 8N1 | 8N1 |
| 프레임 갭 | 10ms (USB 패킷 특성) | 4ms (3.5 char @9600) |
| 데이터 갱신 | 10초 (ODF 변경 가능) | 10초 (ODF 변경 가능) |

---

## 10. 시뮬레이션 알고리즘

### 10-1. 일사량 모델

```mermaid
graph TD
    A["현재 시각 + 연중 일수"] --> B["일조시간 계산<br/>= 12.0 + 2.5 * sin(2PI * (DOY-80) / 365)"]
    B --> C["일출/일몰 계산<br/>sunrise = 12.5 - dayLength/2<br/>sunset = 12.5 + dayLength/2"]
    C --> D{"현재 시각이<br/>일출~일몰?"}
    D -->|No| E["일사량 = 0"]
    D -->|Yes| F["progress = (시각-일출) / (일몰-일출)<br/>일사량 = 1000 * sin(PI * progress)"]
    F --> G["+ 노이즈 (구름 효과)"]
    G --> H["constrain(0 ~ 1100)"]
```

**계절별 일조시간 예시 (서울):**
- 하지 (6월): ~14.5시간 (일출 05:15, 일몰 19:45)
- 동지 (12월): ~9.5시간 (일출 07:45, 일몰 17:15)
- 춘/추분: ~12시간

### 10-2. 온도 모델

```
주간 (05:00~23:00):
  온도 = 22.0 + 8.0 * sin(PI * (시각 - 5.0) / 19.0)
  → 최저 05:00 (~22C), 최고 ~14:30 (~30C)

야간 (23:00~05:00):
  23시 온도에서 최저(~15.6C)까지 선형 냉각
```

### 10-3. 배터리 SOC 모델

```
충전 (PV전력 > 100W):
  SOC += (PV전류 * 경과시간) / 배터리용량(200Ah) * 100
  상한: 100%

방전 (야간):
  SOC -= 2%/h * 경과시간
  하한: 10%
```

---

## 11. Modbus Poll 사용 가이드

### 11-1. USB 테스트 모드 접속 순서

```mermaid
flowchart TD
    A["1. 코드에서 USB_SERIAL_MODE = true 확인"] --> B["2. Arduino IDE로 업로드"]
    B --> C["3. Arduino IDE 시리얼 모니터 닫기"]
    C --> D["4. 장치관리자에서 COM 포트 확인"]
    D --> E["5. Modbus Poll 실행"]
    E --> F["6. Connection > Connect (F3)"]
    F --> G["7. COM 포트, 9600, 8N1, RTU 설정"]
    G --> H["8. Setup > Read/Write Definition (F8)"]
    H --> I["9. 레지스터 읽기 창 설정"]
    I --> J["10. 데이터 모니터링 시작"]

    style A fill:#4CAF50,color:#fff
    style F fill:#FF9800,color:#fff
    style H fill:#2196F3,color:#fff
```

### 11-2. 연결 설정 (Connection > Connect, F3)

| 항목 | 설정값 |
|------|--------|
| Connection | Serial Port |
| Serial Port | RP2040의 COM 포트 (장치관리자 확인) |
| Baud Rate | 9600 |
| Data Bits | 8 |
| Parity | None |
| Stop Bits | 1 |
| Mode | RTU |

### 11-3. 읽기 정의 (Read/Write Definition, F8)

4개 창을 만들어 전체 레지스터를 모니터링한다.

#### 창 1: 기상스테이션

| 항목 | 설정값 |
|------|--------|
| Slave ID | 1 |
| Function | 03 Holding Register |
| Address | 0 |
| Quantity | 5 |
| Scan Rate (ms) | 1000 |

| 주소 | 의미 | 읽은 값 예시 | 실제값 |
|------|------|-------------|--------|
| 0 | 일사량 | 8923 | 892.3 W/m2 (÷10) |
| 1 | 온도 | 285 | 28.5 C (÷10) |
| 2 | 습도 | 382 | 38.2 % (÷10) |
| 3 | 풍속 | 35 | 3.5 m/s (÷10) |
| 4 | 기상상태 | 3 | 맑음 |

#### 창 2: 태양광 발전 (File > New 후 F8)

| 항목 | 설정값 |
|------|--------|
| Slave ID | 1 |
| Function | 03 Holding Register |
| Address | 10 |
| Quantity | 7 |
| Scan Rate (ms) | 1000 |

| 주소 | 의미 | 읽은 값 예시 | 실제값 |
|------|------|-------------|--------|
| 10 | PV 전압 | 392 | 39.2 V (÷10) |
| 11 | PV 전류 | 928 | 9.28 A (÷100) |
| 12 | PV 전력 (상위) | 0 | 32비트 상위 |
| 13 | PV 전력 (하위) | 3456 | 3456 W |
| 14 | 배터리 SOC | 723 | 72.3 % (÷10) |
| 15 | 배터리 전압 | 466 | 46.6 V (÷10) |
| 16 | PV 상태 | 1 | 충전중 |

#### 창 3: 인버터 전력량계 (File > New 후 F8)

| 항목 | 설정값 |
|------|--------|
| Slave ID | 1 |
| Function | 03 Holding Register |
| Address | 20 |
| Quantity | 8 |
| Scan Rate (ms) | 1000 |

| 주소 | 의미 | 읽은 값 예시 | 실제값 |
|------|------|-------------|--------|
| 20 | 출력전력 | 3283 | 3283 W |
| 21 | 일일발전량 (상위) | 0 | 32비트 상위 |
| 22 | 일일발전량 (하위) | 2847 | 2847 Wh |
| 23 | 누적발전량 (상위) | 0 | 32비트 상위 |
| 24 | 누적발전량 (하위) | 1285 | 128.5 kWh (÷10) |
| 25 | 계통전압 | 2198 | 219.8 V (÷10) |
| 26 | 계통주파수 | 6001 | 60.01 Hz (÷100) |
| 27 | 인버터 상태 | 1 | 운전중 |

#### 창 4: 시각 + ODF 설정 (File > New 후 F8)

| 항목 | 설정값 |
|------|--------|
| Slave ID | 1 |
| Function | 03 Holding Register |
| Address | 30 |
| Quantity | 19 |
| Scan Rate (ms) | 1000 |

### 11-4. ODF 설정 변경 (레지스터 쓰기)

1. 메뉴: **Functions > 06 Write Single Register**
2. 설정값 입력 후 **Send** 클릭

**변경 예시:**

```
갱신주기 5초 변경:   Slave=1, Address=40, Value=5
노이즈 레벨 10:      Slave=1, Address=42, Value=10
Slave ID 2로 변경:   Slave=1, Address=41, Value=2
```

### 11-5. 워크스페이스 저장

모든 창 설정 후 **File > Save Workspace As** (`.mbw` 파일)로 저장.
다음 실행 시 **File > Open Workspace** 로 복원.

---

## 12. ODF 런타임 변경 예시

Modbus 마스터에서 FC06으로 설정 변경:

```
// 갱신주기를 5초로 변경
슬레이브: 01, FC: 06, 레지스터: 0028(40), 값: 0005
→ 요청 프레임: 01 06 00 28 00 05 [CRC_Lo] [CRC_Hi]

// 노이즈 레벨을 10으로 변경
슬레이브: 01, FC: 06, 레지스터: 002A(42), 값: 000A
→ 요청 프레임: 01 06 00 2A 00 0A [CRC_Lo] [CRC_Hi]

// Slave ID를 2로 변경
슬레이브: 01, FC: 06, 레지스터: 0029(41), 값: 0002
→ 요청 프레임: 01 06 00 29 00 02 [CRC_Lo] [CRC_Hi]
```

---

## 13. 시리얼 모니터 출력 예시 (RS485 모드)

USB 테스트 모드에서는 디버그 출력이 비활성화되며, RS485 모드에서만 아래와 같이 출력된다.

```
===================================
 PESCO Solar Modbus RTU Emulator
===================================
Mode     : RS485 (Serial1)
Slave ID : 1
Baud Rate: 9600
갱신주기 : 10초
==================================

--- 센서 데이터 갱신 ---
시각: 2026-05-18 14:23:15
일사량: 892.3 W/m2 | 온도: 28.5 C | 습도: 38.2 %
PV: 39.2V / 9.28A | SOC: 72.3%
인버터: 345W | 일일: 2847Wh | 누적: 128.5kWh
```

---

## 14. 코드 주요 변경 이력

| 버전 | 변경 내용 |
|------|---------|
| v1.0 | 초기 구현 - RS485 전용 (Serial1 Modbus, Serial 디버그) |
| v1.1 | USB 테스트 모드 추가 - `USB_SERIAL_MODE` 조건부 컴파일 도입 |

### v1.1 변경 상세

1. **`#define USB_SERIAL_MODE true/false`** 추가 (28행)
2. **`MODBUS_PORT` 매크로** - 모드에 따라 `Serial` 또는 `Serial1` 자동 선택 (46-54행)
3. **`FRAME_GAP_MS` 매크로** - USB 10ms / RS485 4ms 자동 설정
4. **`DEBUG_ON` 매크로** - USB 모드시 디버그 출력 자동 비활성화
5. **`setup()`** - 모드별 시리얼 초기화 분기 (`#if USB_SERIAL_MODE`)
6. **`loop()`** - `Serial1` → `MODBUS_PORT`로 치환
7. **`sendModbusResponse()`** - RS485 DE/RE 핀 제어를 `#if !USB_SERIAL_MODE`로 분기
8. **모든 `Serial.print()` 디버그** - `#if DEBUG_ON`으로 래핑
