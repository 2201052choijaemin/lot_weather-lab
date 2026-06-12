/*
 * PESCO Solar Modbus RTU Emulator
 * Target: Arduino Nano RP2040 Connect
 *
 * 3개의 Modbus RTU 디바이스를 에뮬레이션:
 *   1) 기상스테이션 - 일사량, 온도, 습도, 풍속
 *   2) 태양광 발전  - PV 전압, 전류, 전력, 배터리 SOC
 *   3) 인버터 전력량계 - 출력전력, 일일발전량, 누적발전량
 *
 * NTP를 통해 실시간 시각 동기화 후 시간대별 현실적 센서값 자동 생성
 * Modbus RTU 데이터는 설정 간격(기본 10초)마다 갱신
 * 설정값(ODF)은 Modbus 레지스터 쓰기(FC06/FC16)로 변경 가능
 *
 * Serial  : USB 디버그 출력 (115200 baud)
 * Serial1 : Modbus RTU (TX=D1, RX=D0) -> RS485 트랜시버 연결
 */

#include <WiFiNINA.h>
#include <WiFiUdp.h>
#include <NTPClient.h>
#include <math.h>

// ============================================================
//  동작 모드 선택
// ============================================================
//  true  = USB 시리얼 테스트 모드 (추가 장비 불필요, Modbus Poll에서 USB COM 포트 사용)
//  false = RS485 운영 모드 (Serial1 + RS485 트랜시버, Serial은 디버그 출력)
#define USB_SERIAL_MODE      true

// ============================================================
//  사용자 설정 (ODF - Operator Defined Fields)
//  아래 값들은 Modbus 레지스터 쓰기로도 런타임 변경 가능
// ============================================================

// -- WiFi 설정 --
const char WIFI_SSID[]     = "iptime_new_24";
const char WIFI_PASSWORD[] = "ksh89377";
// -- Modbus RTU 설정 --
#define MODBUS_SLAVE_ID      1          // Modbus 슬레이브 주소 (1-247)
#define MODBUS_BAUD_RATE     9600       // 시리얼 통신속도
#define RS485_DE_RE_PIN      2          // RS485 트랜시버 DE/RE 핀 (-1: 미사용)

// ============================================================
//  모드별 시리얼 포트 자동 설정
// ============================================================
#if USB_SERIAL_MODE
  #define MODBUS_PORT      Serial      // USB CDC로 Modbus 통신
  #define FRAME_GAP_MS     10          // USB는 패킷 단위 → 프레임 갭 넉넉히
  #define DEBUG_ON         false       // USB를 Modbus로 쓰므로 디버그 OFF
#else
  #define MODBUS_PORT      Serial1     // HW UART → RS485 트랜시버
  #define FRAME_GAP_MS     4           // 9600baud 3.5char ~= 4ms
  #define DEBUG_ON         true        // USB Serial로 디버그 출력
#endif

// -- 데이터 갱신 주기 --
#define DATA_REFRESH_SEC     10         // 센서 데이터 갱신 주기 (초)

// -- NTP 설정 --
#define NTP_SERVER           "pool.ntp.org"
#define UTC_OFFSET_HOURS     9          // UTC+9 (한국 표준시)
#define NTP_SYNC_INTERVAL_MS 60000     // NTP 재동기화 주기 (ms)

// -- 설치 위치 (서울) --
#define SITE_LATITUDE        37.5665
#define SITE_LONGITUDE       126.9780

// -- 태양광 패널 사양 --
#define PANEL_RATED_POWER_W  5000.0     // 정격출력 (W)
#define PANEL_VOC_V          48.0       // 개방전압 (V)
#define PANEL_VMP_V          40.0       // 최대출력점 전압 (V)
#define PANEL_ISC_A          12.5       // 단락전류 (A)
#define PANEL_IMP_A          10.4       // 최대출력점 전류 (A)
#define INVERTER_EFF         0.95       // 인버터 효율

// -- 배터리 사양 --
#define BATTERY_CAP_AH       200.0      // 배터리 용량 (Ah)
#define BATTERY_NOM_V        48.0       // 공칭전압 (V)
#define SOC_INITIAL_PCT      50.0       // 초기 SOC (%)
#define SOC_NIGHT_DRAIN_PCT  2.0        // 야간 SOC 감소율 (%/h)

// -- 시뮬레이션 파라미터 --
#define MAX_IRRADIANCE_WM2   1000.0     // 최대 일사량 (W/m2)
#define BASE_TEMP_C          22.0       // 기준 온도 (C)
#define TEMP_SWING_C         8.0        // 일교차 진폭 (C)
#define BASE_HUMIDITY_PCT    55.0       // 기준 습도 (%)
#define HUMIDITY_SWING_PCT   20.0       // 습도 변동폭 (%)
#define NOISE_LEVEL          5          // 노이즈 레벨 (0-100)

// -- 계통 파라미터 --
#define GRID_VOLTAGE_V       220.0      // 공칭 계통전압 (V)
#define GRID_FREQ_HZ         60.0       // 공칭 계통주파수 (Hz)

// ============================================================
//  Modbus 레지스터 맵 (Holding Registers)
//  모든 값은 uint16_t, 음수는 2의 보수, 소수는 스케일링
// ============================================================

// 기상스테이션 (주소 0-9)
#define REG_IRRADIANCE       0     // 일사량     W/m2 x10
#define REG_TEMPERATURE      1     // 온도       C x10 (signed)
#define REG_HUMIDITY         2     // 습도       % x10
#define REG_WIND_SPEED       3     // 풍속       m/s x10
#define REG_WEATHER_STATUS   4     // 기상상태   0=야간 1=흐림 2=구름 3=맑음

// 태양광 발전 (주소 10-19)
#define REG_PV_VOLTAGE       10    // PV 전압    V x10
#define REG_PV_CURRENT       11    // PV 전류    A x100
#define REG_PV_POWER_HI      12    // PV 전력    W (상위 16비트)
#define REG_PV_POWER_LO      13    // PV 전력    W (하위 16비트)
#define REG_BATTERY_SOC      14    // 배터리 SOC % x10
#define REG_BATTERY_VOLTAGE  15    // 배터리 전압 V x10
#define REG_PV_STATUS        16    // PV 상태    0=정지 1=충전중 2=만충전

// 인버터 전력량계 (주소 20-29)
#define REG_INV_POWER        20    // 출력전력   W
#define REG_INV_DAILY_HI     21    // 일일발전량 Wh (상위 16비트)
#define REG_INV_DAILY_LO     22    // 일일발전량 Wh (하위 16비트)
#define REG_INV_TOTAL_HI     23    // 누적발전량 kWh x10 (상위 16비트)
#define REG_INV_TOTAL_LO     24    // 누적발전량 kWh x10 (하위 16비트)
#define REG_GRID_VOLTAGE     25    // 계통전압   V x10
#define REG_GRID_FREQ        26    // 계통주파수 Hz x100
#define REG_INV_STATUS       27    // 인버터상태 0=정지 1=운전 2=고장

// 시각 (주소 30-39)
#define REG_YEAR             30    // 연
#define REG_MONTH            31    // 월 (1-12)
#define REG_DAY              32    // 일 (1-31)
#define REG_HOUR             33    // 시 (0-23)
#define REG_MINUTE           34    // 분 (0-59)
#define REG_SECOND           35    // 초 (0-59)

// ODF 설정 레지스터 (주소 40-49) - 읽기/쓰기 가능
#define REG_CFG_REFRESH      40    // 갱신주기 (초)
#define REG_CFG_SLAVE_ID     41    // Modbus 슬레이브 ID
#define REG_CFG_NOISE        42    // 노이즈 레벨 (0-100)
#define REG_CFG_PANEL_POWER  43    // 패널 정격출력 (W) - 100W 단위
#define REG_CFG_BATT_CAP     44    // 배터리 용량 (Ah)
#define REG_CFG_INV_EFF      45    // 인버터 효율 (% x10)
#define REG_CFG_UTC_OFFSET   46    // UTC 오프셋 (시간, signed)
#define REG_CFG_GRID_VOLT    47    // 공칭 계통전압 (V)
#define REG_CFG_GRID_FREQ    48    // 공칭 계통주파수 (Hz x10)

#define TOTAL_REGISTERS      50

// ============================================================
//  전역 변수
// ============================================================

uint16_t holdingRegisters[TOTAL_REGISTERS];

WiFiUDP ntpUDP;
NTPClient timeClient(ntpUDP, NTP_SERVER, UTC_OFFSET_HOURS * 3600L, NTP_SYNC_INTERVAL_MS);

unsigned long lastRefreshTime = 0;
float currentSOC         = SOC_INITIAL_PCT;
float dailyEnergy_Wh     = 0.0;
float totalEnergy_kWh    = 0.0;
int   lastDay            = -1;
bool  wifiConnected      = false;

// 런타임 ODF (레지스터 쓰기로 변경 가능)
uint8_t  runtimeSlaveId     = MODBUS_SLAVE_ID;
uint32_t runtimeRefreshMs   = (uint32_t)DATA_REFRESH_SEC * 1000;
float    runtimeNoise       = NOISE_LEVEL / 100.0;
float    runtimePanelPower  = PANEL_RATED_POWER_W;
float    runtimeBattCap     = BATTERY_CAP_AH;
float    runtimeInvEff      = INVERTER_EFF;
int      runtimeUtcOffset   = UTC_OFFSET_HOURS;
float    runtimeGridVolt    = GRID_VOLTAGE_V;
float    runtimeGridFreq    = GRID_FREQ_HZ;

// Modbus 수신 버퍼
#define MODBUS_BUF_SIZE 256
uint8_t  modbusBuf[MODBUS_BUF_SIZE];
uint8_t  modbusRespBuf[MODBUS_BUF_SIZE];
int      modbusIdx      = 0;
unsigned long lastByteTime = 0;

// ============================================================
//  함수 선언
// ============================================================

void    connectWiFi();
void    updateSensorData();
float   calcIrradiance(float hour, int dayOfYear);
float   calcTemperature(float hour);
float   calcHumidity(float hour);
float   applyNoise(float value, float range);
void    setRegister32(int regHi, uint32_t value);
void    processModbusRequest();
void    handleReadRegisters(uint8_t slaveId, uint8_t fc);
void    handleWriteSingleRegister(uint8_t slaveId, uint8_t fc);
void    handleWriteMultipleRegisters(uint8_t slaveId, uint8_t fc);
void    sendModbusException(uint8_t slaveId, uint8_t fc, uint8_t excCode);
void    sendModbusResponse(uint8_t* resp, int len);
uint16_t modbusCalcCRC(uint8_t* buf, int len);
void    applyOdfFromRegisters();
void    debugPrintData();

// ============================================================
//  SETUP
// ============================================================

void setup() {
#if USB_SERIAL_MODE
  // USB 테스트 모드: Serial을 Modbus RTU로 사용
  Serial.begin(MODBUS_BAUD_RATE);
  while (!Serial) { ; }  // USB CDC 연결 대기
#else
  // RS485 운영 모드: Serial=디버그, Serial1=Modbus
  Serial.begin(115200);
  delay(2000);
  Serial1.begin(MODBUS_BAUD_RATE);

  // RS485 DE/RE 핀 초기화
  if (RS485_DE_RE_PIN >= 0) {
    pinMode(RS485_DE_RE_PIN, OUTPUT);
    digitalWrite(RS485_DE_RE_PIN, LOW);  // 수신모드
  }
#endif

  // 레지스터 초기화
  memset(holdingRegisters, 0, sizeof(holdingRegisters));
  holdingRegisters[REG_CFG_REFRESH]     = DATA_REFRESH_SEC;
  holdingRegisters[REG_CFG_SLAVE_ID]    = MODBUS_SLAVE_ID;
  holdingRegisters[REG_CFG_NOISE]       = NOISE_LEVEL;
  holdingRegisters[REG_CFG_PANEL_POWER] = (uint16_t)(PANEL_RATED_POWER_W / 100);
  holdingRegisters[REG_CFG_BATT_CAP]    = (uint16_t)BATTERY_CAP_AH;
  holdingRegisters[REG_CFG_INV_EFF]     = (uint16_t)(INVERTER_EFF * 1000);
  holdingRegisters[REG_CFG_UTC_OFFSET]  = (int16_t)UTC_OFFSET_HOURS;
  holdingRegisters[REG_CFG_GRID_VOLT]   = (uint16_t)GRID_VOLTAGE_V;
  holdingRegisters[REG_CFG_GRID_FREQ]   = (uint16_t)(GRID_FREQ_HZ * 10);

  // 난수 시드
  randomSeed(analogRead(A0));

  // WiFi 연결
  connectWiFi();

  // NTP 초기화
  if (wifiConnected) {
    timeClient.begin();
    timeClient.update();
  }

  // 초기 센서 데이터 생성
  updateSensorData();

#if DEBUG_ON
  Serial.print(F("NTP Time: "));
  Serial.println(timeClient.getFormattedTime());
  Serial.println(F("==================================="));
  Serial.println(F(" PESCO Solar Modbus RTU Emulator"));
  Serial.println(F("==================================="));
  Serial.print(F("Mode     : RS485 (Serial1)\n"));
  Serial.print(F("Slave ID : ")); Serial.println(runtimeSlaveId);
  Serial.print(F("Baud Rate: ")); Serial.println(MODBUS_BAUD_RATE);
  Serial.print(F("갱신주기 : ")); Serial.print(runtimeRefreshMs / 1000); Serial.println(F("초"));
  Serial.println(F("==================================\n"));
#endif
}

// ============================================================
//  MAIN LOOP
// ============================================================

void loop() {
  unsigned long now = millis();

  // NTP 주기적 갱신
  if (wifiConnected) {
    timeClient.update();
  }

  // 센서 데이터 갱신
  if (now - lastRefreshTime >= runtimeRefreshMs) {
    lastRefreshTime = now;
    updateSensorData();
  }

  // Modbus RTU 수신 처리
  while (MODBUS_PORT.available()) {
    if (modbusIdx < MODBUS_BUF_SIZE) {
      modbusBuf[modbusIdx++] = MODBUS_PORT.read();
    } else {
      MODBUS_PORT.read();  // 버퍼 초과시 버림
    }
    lastByteTime = now;
  }

  // Modbus RTU 프레임 감지
  // USB 모드: 패킷 단위 수신이므로 갭을 넉넉히 (10ms)
  // RS485 모드: 3.5 문자 시간 침묵 (9600baud ~= 4ms)
  if (modbusIdx > 0 && (now - lastByteTime >= FRAME_GAP_MS)) {
    processModbusRequest();
    modbusIdx = 0;
  }
}

// ============================================================
//  WiFi 연결
// ============================================================

void connectWiFi() {
  if (WiFi.status() == WL_NO_MODULE) {
#if DEBUG_ON
    Serial.println(F("[WiFi] 모듈 미감지 - NTP 없이 동작"));
#endif
    return;
  }

#if DEBUG_ON
  Serial.print(F("[WiFi] 연결중: "));
  Serial.println(WIFI_SSID);
#endif

  for (int i = 0; i < 20; i++) {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    delay(1000);
    if (WiFi.status() == WL_CONNECTED) break;
  }

  if (WiFi.status() == WL_CONNECTED) {
    wifiConnected = true;
#if DEBUG_ON
    Serial.print(F("[WiFi] 연결 완료, IP: "));
    Serial.println(WiFi.localIP());
#endif
  }
}

// ============================================================
//  센서 데이터 갱신
// ============================================================

void updateSensorData() {
  // 현재 시각 가져오기
  unsigned long epochTime = timeClient.getEpochTime();
  int curHour   = timeClient.getHours();
  int curMinute = timeClient.getMinutes();
  int curSecond = timeClient.getSeconds();
  float hourDec = curHour + curMinute / 60.0 + curSecond / 3600.0;

  // Unix epoch -> 날짜 계산
  unsigned long remainDays = epochTime / 86400UL;
  int year = 1970;
  while (true) {
    int diy = (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) ? 366 : 365;
    if (remainDays < (unsigned long)diy) break;
    remainDays -= diy;
    year++;
  }

  int monthDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) monthDays[1] = 29;

  int month = 1;
  while (remainDays >= (unsigned long)monthDays[month - 1]) {
    remainDays -= monthDays[month - 1];
    month++;
  }
  int day = remainDays + 1;

  // 연중 일수 계산
  int dayOfYear = 0;
  for (int m = 0; m < month - 1; m++) dayOfYear += monthDays[m];
  dayOfYear += day;

  // 자정에 일일발전량 리셋
  if (lastDay != day) {
    dailyEnergy_Wh = 0.0;
    lastDay = day;
  }

  // ---- 1) 기상스테이션 ----
  float irradiance = calcIrradiance(hourDec, dayOfYear);
  float temperature = calcTemperature(hourDec);
  float humidity = calcHumidity(hourDec);
  float windSpeed = 2.0 + applyNoise(1.5, 2.0);
  if (windSpeed < 0.0) windSpeed = 0.0;
  if (windSpeed > 20.0) windSpeed = 20.0;

  int weatherSt = 0;  // 야간
  if (irradiance > 0) {
    if (irradiance > 600)      weatherSt = 3;  // 맑음
    else if (irradiance > 300) weatherSt = 2;  // 구름많음
    else                       weatherSt = 1;  // 흐림
  }

  holdingRegisters[REG_IRRADIANCE]     = (uint16_t)(irradiance * 10);
  holdingRegisters[REG_TEMPERATURE]    = (uint16_t)((int16_t)(temperature * 10));
  holdingRegisters[REG_HUMIDITY]       = (uint16_t)(humidity * 10);
  holdingRegisters[REG_WIND_SPEED]     = (uint16_t)(windSpeed * 10);
  holdingRegisters[REG_WEATHER_STATUS] = (uint16_t)weatherSt;

  // ---- 2) 태양광 발전 ----
  float irrRatio = irradiance / MAX_IRRADIANCE_WM2;
  float pvVoltage = 0.0;
  float pvCurrent = 0.0;
  float pvPower   = 0.0;

  if (irradiance > 10.0) {
    pvVoltage = PANEL_VMP_V * (0.85 + 0.15 * irrRatio);
    pvVoltage += applyNoise(0, pvVoltage * runtimeNoise * 0.3);
    pvVoltage = constrain(pvVoltage, 0, PANEL_VOC_V);

    pvCurrent = PANEL_IMP_A * irrRatio;
    pvCurrent += applyNoise(0, pvCurrent * runtimeNoise);
    pvCurrent = constrain(pvCurrent, 0, PANEL_ISC_A);

    pvPower = pvVoltage * pvCurrent;
    if (pvPower > runtimePanelPower) pvPower = runtimePanelPower;
  }

  // 배터리 SOC 시뮬레이션
  float refreshHours = runtimeRefreshMs / 3600000.0;
  if (pvPower > 100.0) {
    float chargeAh = pvCurrent * refreshHours;
    currentSOC += (chargeAh / runtimeBattCap) * 100.0;
    if (currentSOC > 100.0) currentSOC = 100.0;
  } else {
    currentSOC -= SOC_NIGHT_DRAIN_PCT * refreshHours;
    if (currentSOC < 10.0) currentSOC = 10.0;
  }

  float battVoltage = BATTERY_NOM_V * (0.90 + 0.10 * (currentSOC / 100.0));

  int pvStatus = 0;  // 정지
  if (pvPower > 100.0)    pvStatus = 1;  // 충전중
  if (currentSOC >= 99.5) pvStatus = 2;  // 만충전

  holdingRegisters[REG_PV_VOLTAGE]      = (uint16_t)(pvVoltage * 10);
  holdingRegisters[REG_PV_CURRENT]      = (uint16_t)(pvCurrent * 100);
  setRegister32(REG_PV_POWER_HI, (uint32_t)pvPower);
  holdingRegisters[REG_BATTERY_SOC]     = (uint16_t)(currentSOC * 10);
  holdingRegisters[REG_BATTERY_VOLTAGE] = (uint16_t)(battVoltage * 10);
  holdingRegisters[REG_PV_STATUS]       = (uint16_t)pvStatus;

  // ---- 3) 인버터 전력량계 ----
  float invPower = pvPower * runtimeInvEff;
  dailyEnergy_Wh  += invPower * refreshHours;
  totalEnergy_kWh += invPower * refreshHours / 1000.0;

  float gVolt = runtimeGridVolt + applyNoise(0, 3.0);
  float gFreq = runtimeGridFreq + applyNoise(0, 0.15);

  int invStatus = (invPower > 10.0) ? 1 : 0;

  holdingRegisters[REG_INV_POWER] = (uint16_t)invPower;
  setRegister32(REG_INV_DAILY_HI, (uint32_t)dailyEnergy_Wh);
  setRegister32(REG_INV_TOTAL_HI, (uint32_t)(totalEnergy_kWh * 10));
  holdingRegisters[REG_GRID_VOLTAGE] = (uint16_t)(gVolt * 10);
  holdingRegisters[REG_GRID_FREQ]    = (uint16_t)(gFreq * 100);
  holdingRegisters[REG_INV_STATUS]   = (uint16_t)invStatus;

  // ---- 시각 레지스터 ----
  holdingRegisters[REG_YEAR]   = (uint16_t)year;
  holdingRegisters[REG_MONTH]  = (uint16_t)month;
  holdingRegisters[REG_DAY]    = (uint16_t)day;
  holdingRegisters[REG_HOUR]   = (uint16_t)curHour;
  holdingRegisters[REG_MINUTE] = (uint16_t)curMinute;
  holdingRegisters[REG_SECOND] = (uint16_t)curSecond;

  // ODF 설정 반영
  applyOdfFromRegisters();

  // 디버그 출력
  debugPrintData();
}

// ============================================================
//  태양광 시뮬레이션 함수
// ============================================================

float calcIrradiance(float hour, int dayOfYear) {
  // 서울 기준 일출/일몰 시뮬레이션
  // 동지(~12월 22일, doy=356): 일조시간 ~9.5h
  // 하지(~6월 21일, doy=172): 일조시간 ~14.5h
  float dayLength = 12.0 + 2.5 * sin(2.0 * M_PI * (dayOfYear - 80) / 365.0);
  float solarNoon = 12.5;  // 서울 태양 남중시각 ~12:30
  float sunrise   = solarNoon - dayLength / 2.0;
  float sunset    = solarNoon + dayLength / 2.0;

  if (hour < sunrise || hour > sunset) {
    return 0.0;
  }

  float progress = (hour - sunrise) / (sunset - sunrise);
  float irr = MAX_IRRADIANCE_WM2 * sin(M_PI * progress);

  // 구름 효과 (랜덤)
  irr += applyNoise(0, irr * runtimeNoise);
  return constrain(irr, 0.0, MAX_IRRADIANCE_WM2 * 1.1);
}

float calcTemperature(float hour) {
  // 최저 ~05:30, 최고 ~14:30
  float temp;
  if (hour >= 5.0 && hour <= 23.0) {
    temp = BASE_TEMP_C + TEMP_SWING_C * sin(M_PI * (hour - 5.0) / 19.0);
  } else {
    // 야간: 서서히 냉각
    float nightHour = (hour < 5.0) ? (hour + 24.0 - 23.0) : (hour - 23.0);
    float nightTotal = 6.0;  // 23시~05시
    temp = BASE_TEMP_C + TEMP_SWING_C * sin(M_PI * 18.0 / 19.0);
    float minTemp = BASE_TEMP_C - TEMP_SWING_C * 0.8;
    temp = temp + (minTemp - temp) * (nightHour / nightTotal);
  }

  temp += applyNoise(0, 1.0);
  return temp;
}

float calcHumidity(float hour) {
  // 온도와 역상관: 새벽에 높고 오후에 낮음
  float hum = BASE_HUMIDITY_PCT - HUMIDITY_SWING_PCT * sin(M_PI * (hour - 5.0) / 18.0);

  if (hour < 7.0 || hour > 19.0) hum += 8.0;

  hum += applyNoise(0, 3.0);
  return constrain(hum, 20.0, 98.0);
}

float applyNoise(float base, float range) {
  return base + ((float)random(-1000, 1001) / 1000.0) * range;
}

void setRegister32(int regHi, uint32_t value) {
  holdingRegisters[regHi]     = (uint16_t)(value >> 16);
  holdingRegisters[regHi + 1] = (uint16_t)(value & 0xFFFF);
}

// ============================================================
//  ODF 설정 반영
// ============================================================

void applyOdfFromRegisters() {
  // 갱신주기
  uint16_t cfgRefresh = holdingRegisters[REG_CFG_REFRESH];
  if (cfgRefresh >= 1 && cfgRefresh <= 3600) {
    runtimeRefreshMs = (uint32_t)cfgRefresh * 1000;
  }

  // Slave ID
  uint16_t cfgSlaveId = holdingRegisters[REG_CFG_SLAVE_ID];
  if (cfgSlaveId >= 1 && cfgSlaveId <= 247) {
    runtimeSlaveId = (uint8_t)cfgSlaveId;
  }

  // 노이즈 레벨
  uint16_t cfgNoise = holdingRegisters[REG_CFG_NOISE];
  if (cfgNoise <= 100) {
    runtimeNoise = cfgNoise / 100.0;
  }

  // 패널 정격출력 (100W 단위)
  uint16_t cfgPanel = holdingRegisters[REG_CFG_PANEL_POWER];
  if (cfgPanel >= 1 && cfgPanel <= 500) {
    runtimePanelPower = cfgPanel * 100.0;
  }

  // 배터리 용량
  uint16_t cfgBatt = holdingRegisters[REG_CFG_BATT_CAP];
  if (cfgBatt >= 10 && cfgBatt <= 10000) {
    runtimeBattCap = (float)cfgBatt;
  }

  // 인버터 효율 (x1000)
  uint16_t cfgEff = holdingRegisters[REG_CFG_INV_EFF];
  if (cfgEff >= 500 && cfgEff <= 1000) {
    runtimeInvEff = cfgEff / 1000.0;
  }

  // UTC 오프셋
  int16_t cfgUtc = (int16_t)holdingRegisters[REG_CFG_UTC_OFFSET];
  if (cfgUtc >= -12 && cfgUtc <= 14) {
    if (cfgUtc != runtimeUtcOffset) {
      runtimeUtcOffset = cfgUtc;
      timeClient.setTimeOffset(runtimeUtcOffset * 3600L);
    }
  }

  // 계통전압
  uint16_t cfgGV = holdingRegisters[REG_CFG_GRID_VOLT];
  if (cfgGV >= 100 && cfgGV <= 480) {
    runtimeGridVolt = (float)cfgGV;
  }

  // 계통주파수 (x10)
  uint16_t cfgGF = holdingRegisters[REG_CFG_GRID_FREQ];
  if (cfgGF >= 450 && cfgGF <= 650) {
    runtimeGridFreq = cfgGF / 10.0;
  }
}

// ============================================================
//  Modbus RTU 슬레이브
// ============================================================

void processModbusRequest() {
  // 최소 프레임: SlaveID(1)+FC(1)+Data(2)+CRC(2) = 6바이트
  if (modbusIdx < 6) return;

  // CRC 검증
  uint16_t rxCRC = (uint16_t)modbusBuf[modbusIdx - 1] << 8 | modbusBuf[modbusIdx - 2];
  uint16_t calcCRC = modbusCalcCRC(modbusBuf, modbusIdx - 2);
  if (rxCRC != calcCRC) return;  // CRC 오류 무시

  uint8_t slaveId = modbusBuf[0];
  uint8_t fc      = modbusBuf[1];

  // 대상 확인 (자기 주소 또는 브로드캐스트)
  if (slaveId != runtimeSlaveId && slaveId != 0) return;

  switch (fc) {
    case 0x03:  // Read Holding Registers
    case 0x04:  // Read Input Registers (동일 데이터)
      handleReadRegisters(slaveId, fc);
      break;
    case 0x06:  // Write Single Register
      handleWriteSingleRegister(slaveId, fc);
      break;
    case 0x10:  // Write Multiple Registers
      handleWriteMultipleRegisters(slaveId, fc);
      break;
    default:
      sendModbusException(slaveId, fc, 0x01);  // Illegal Function
      break;
  }
}

void handleReadRegisters(uint8_t slaveId, uint8_t fc) {
  if (modbusIdx < 8) return;

  uint16_t startAddr = (uint16_t)modbusBuf[2] << 8 | modbusBuf[3];
  uint16_t quantity  = (uint16_t)modbusBuf[4] << 8 | modbusBuf[5];

  if (quantity < 1 || quantity > 125) {
    sendModbusException(slaveId, fc, 0x03);  // Illegal Data Value
    return;
  }
  if (startAddr + quantity > TOTAL_REGISTERS) {
    sendModbusException(slaveId, fc, 0x02);  // Illegal Data Address
    return;
  }

  // 브로드캐스트에는 응답하지 않음
  if (slaveId == 0) return;

  int respLen = 0;
  modbusRespBuf[respLen++] = slaveId;
  modbusRespBuf[respLen++] = fc;
  modbusRespBuf[respLen++] = (uint8_t)(quantity * 2);

  for (uint16_t i = 0; i < quantity; i++) {
    modbusRespBuf[respLen++] = (holdingRegisters[startAddr + i] >> 8) & 0xFF;
    modbusRespBuf[respLen++] = holdingRegisters[startAddr + i] & 0xFF;
  }

  uint16_t crc = modbusCalcCRC(modbusRespBuf, respLen);
  modbusRespBuf[respLen++] = crc & 0xFF;
  modbusRespBuf[respLen++] = (crc >> 8) & 0xFF;

  sendModbusResponse(modbusRespBuf, respLen);
}

void handleWriteSingleRegister(uint8_t slaveId, uint8_t fc) {
  if (modbusIdx < 8) return;

  uint16_t regAddr  = (uint16_t)modbusBuf[2] << 8 | modbusBuf[3];
  uint16_t regValue = (uint16_t)modbusBuf[4] << 8 | modbusBuf[5];

  // ODF 설정 레지스터만 쓰기 허용 (40-49)
  if (regAddr < 40 || regAddr >= TOTAL_REGISTERS) {
    sendModbusException(slaveId, fc, 0x02);
    return;
  }

  holdingRegisters[regAddr] = regValue;

#if DEBUG_ON
  Serial.print(F("[Modbus] REG["));
  Serial.print(regAddr);
  Serial.print(F("] = "));
  Serial.println(regValue);
#endif

  if (slaveId == 0) return;  // 브로드캐스트 응답 없음

  // FC06 응답: 요청 에코
  int respLen = 0;
  modbusRespBuf[respLen++] = slaveId;
  modbusRespBuf[respLen++] = fc;
  modbusRespBuf[respLen++] = (regAddr >> 8) & 0xFF;
  modbusRespBuf[respLen++] = regAddr & 0xFF;
  modbusRespBuf[respLen++] = (regValue >> 8) & 0xFF;
  modbusRespBuf[respLen++] = regValue & 0xFF;

  uint16_t crc = modbusCalcCRC(modbusRespBuf, respLen);
  modbusRespBuf[respLen++] = crc & 0xFF;
  modbusRespBuf[respLen++] = (crc >> 8) & 0xFF;

  sendModbusResponse(modbusRespBuf, respLen);
}

void handleWriteMultipleRegisters(uint8_t slaveId, uint8_t fc) {
  if (modbusIdx < 11) return;

  uint16_t startAddr = (uint16_t)modbusBuf[2] << 8 | modbusBuf[3];
  uint16_t quantity  = (uint16_t)modbusBuf[4] << 8 | modbusBuf[5];
  uint8_t  byteCount = modbusBuf[6];

  if (quantity < 1 || quantity > 123 || byteCount != quantity * 2) {
    sendModbusException(slaveId, fc, 0x03);
    return;
  }
  if (startAddr < 40 || startAddr + quantity > TOTAL_REGISTERS) {
    sendModbusException(slaveId, fc, 0x02);
    return;
  }

  for (uint16_t i = 0; i < quantity; i++) {
    holdingRegisters[startAddr + i] =
      (uint16_t)modbusBuf[7 + i * 2] << 8 | modbusBuf[7 + i * 2 + 1];
  }

#if DEBUG_ON
  Serial.print(F("[Modbus] REG["));
  Serial.print(startAddr);
  Serial.print(F("-"));
  Serial.print(startAddr + quantity - 1);
  Serial.println(F("] 다중쓰기 완료"));
#endif

  if (slaveId == 0) return;

  int respLen = 0;
  modbusRespBuf[respLen++] = slaveId;
  modbusRespBuf[respLen++] = fc;
  modbusRespBuf[respLen++] = (startAddr >> 8) & 0xFF;
  modbusRespBuf[respLen++] = startAddr & 0xFF;
  modbusRespBuf[respLen++] = (quantity >> 8) & 0xFF;
  modbusRespBuf[respLen++] = quantity & 0xFF;

  uint16_t crc = modbusCalcCRC(modbusRespBuf, respLen);
  modbusRespBuf[respLen++] = crc & 0xFF;
  modbusRespBuf[respLen++] = (crc >> 8) & 0xFF;

  sendModbusResponse(modbusRespBuf, respLen);
}

void sendModbusException(uint8_t slaveId, uint8_t fc, uint8_t excCode) {
  if (slaveId == 0) return;

  modbusRespBuf[0] = slaveId;
  modbusRespBuf[1] = fc | 0x80;
  modbusRespBuf[2] = excCode;

  uint16_t crc = modbusCalcCRC(modbusRespBuf, 3);
  modbusRespBuf[3] = crc & 0xFF;
  modbusRespBuf[4] = (crc >> 8) & 0xFF;

  sendModbusResponse(modbusRespBuf, 5);
}

void sendModbusResponse(uint8_t* resp, int len) {
#if !USB_SERIAL_MODE
  if (RS485_DE_RE_PIN >= 0) {
    digitalWrite(RS485_DE_RE_PIN, HIGH);   // 송신모드
    delayMicroseconds(100);
  }
#endif

  MODBUS_PORT.write(resp, len);
  MODBUS_PORT.flush();

#if !USB_SERIAL_MODE
  if (RS485_DE_RE_PIN >= 0) {
    delayMicroseconds(100);
    digitalWrite(RS485_DE_RE_PIN, LOW);    // 수신모드
  }
#endif
}

uint16_t modbusCalcCRC(uint8_t* buf, int len) {
  uint16_t crc = 0xFFFF;
  for (int i = 0; i < len; i++) {
    crc ^= buf[i];
    for (int j = 0; j < 8; j++) {
      if (crc & 0x0001) {
        crc >>= 1;
        crc ^= 0xA001;
      } else {
        crc >>= 1;
      }
    }
  }
  return crc;
}

// ============================================================
//  디버그 출력
// ============================================================

void debugPrintData() {
#if DEBUG_ON
  Serial.println(F("--- 센서 데이터 갱신 ---"));

  // 시각
  Serial.print(F("시각: "));
  Serial.print(holdingRegisters[REG_YEAR]);      Serial.print(F("-"));
  if (holdingRegisters[REG_MONTH] < 10) Serial.print(F("0"));
  Serial.print(holdingRegisters[REG_MONTH]);     Serial.print(F("-"));
  if (holdingRegisters[REG_DAY] < 10) Serial.print(F("0"));
  Serial.print(holdingRegisters[REG_DAY]);       Serial.print(F(" "));
  if (holdingRegisters[REG_HOUR] < 10) Serial.print(F("0"));
  Serial.print(holdingRegisters[REG_HOUR]);      Serial.print(F(":"));
  if (holdingRegisters[REG_MINUTE] < 10) Serial.print(F("0"));
  Serial.print(holdingRegisters[REG_MINUTE]);    Serial.print(F(":"));
  if (holdingRegisters[REG_SECOND] < 10) Serial.print(F("0"));
  Serial.println(holdingRegisters[REG_SECOND]);

  // 기상
  Serial.print(F("일사량: "));
  Serial.print(holdingRegisters[REG_IRRADIANCE] / 10.0, 1);
  Serial.print(F(" W/m2 | 온도: "));
  Serial.print((int16_t)holdingRegisters[REG_TEMPERATURE] / 10.0, 1);
  Serial.print(F(" C | 습도: "));
  Serial.print(holdingRegisters[REG_HUMIDITY] / 10.0, 1);
  Serial.println(F(" %"));

  // PV
  Serial.print(F("PV: "));
  Serial.print(holdingRegisters[REG_PV_VOLTAGE] / 10.0, 1);
  Serial.print(F("V / "));
  Serial.print(holdingRegisters[REG_PV_CURRENT] / 100.0, 2);
  Serial.print(F("A | SOC: "));
  Serial.print(holdingRegisters[REG_BATTERY_SOC] / 10.0, 1);
  Serial.println(F("%"));

  // 인버터
  Serial.print(F("인버터: "));
  Serial.print(holdingRegisters[REG_INV_POWER]);
  Serial.print(F("W | 일일: "));
  uint32_t daily = ((uint32_t)holdingRegisters[REG_INV_DAILY_HI] << 16) |
                   holdingRegisters[REG_INV_DAILY_LO];
  Serial.print(daily);
  Serial.print(F("Wh | 누적: "));
  uint32_t total = ((uint32_t)holdingRegisters[REG_INV_TOTAL_HI] << 16) |
                   holdingRegisters[REG_INV_TOTAL_LO];
  Serial.print(total / 10.0, 1);
  Serial.println(F("kWh"));

  Serial.println();
#endif
}
