import streamlit as st
import pandas as pd
import plotly.graph_objects as go
import ml_shared as ms
import json
import time
from pathlib import Path
import pymysql

def get_realtime_data():
    """도커 MySQL에서 실제 실시간 태양광 데이터를 컬럼명 에러 없이 안전하게 가져오는 함수"""
    conn = pymysql.connect(
        host="localhost",
        user="weather",          
        password="weatherpass",  
        database="weather",      
        charset="utf8mb4",
        cursorclass=pymysql.cursors.DictCursor
    )
    try:
        with conn.cursor() as cursor:
            # 1. 먼저 테이블의 실제 컬럼 이름들이 무엇인지 확인 (에러 방지용 방어 코드)
            cursor.execute("DESCRIBE power_realtime")
            columns = [row['Field'] for row in cursor.fetchall()]
            
            # 2. 시간 컬럼명 후보군 자동 매칭 (timestamp, created_at, obs_time, reg_date 등)
            time_col = None
            for candidate in ['timestamp', 'created_at', 'obs_time', 'time', 'reg_date']:
                if candidate in columns:
                    time_col = candidate
                    break
            
            # 만약 후보군에 없다면 첫 번째 컬럼을 강제로 지정
            if not time_col:
                time_col = columns[0]
            
            # 3. 자동 매칭된 컬럼명으로 데이터 조회 (Unknown column 에러 원천 차단)
            sql = f"SELECT {time_col} AS time_index, power_kw FROM power_realtime ORDER BY {time_col} DESC LIMIT 100"
            cursor.execute(sql)
            result = cursor.fetchall()
            
            df = pd.DataFrame(result)
            if not df.empty:
                df['time_index'] = pd.to_datetime(df['time_index'])
                df = df.sort_values('time_index').set_index('time_index')
            return df
    finally:
        conn.close()

# 웹페이지 기본 레이아웃 설정
st.set_page_config(page_title="실시간 태양광 관제탑", layout="wide")

st.title("⚡ 실제 태양광 발전 실시간 모니터링 관제 시스템")
st.markdown("기상청 동기화를 대기하지 않고, 현재 유입되는 실제 발전량(`power_realtime`)을 즉시 시각화합니다.")

# 실시간 동적 갱신을 위한 도커 감시 공간 정의
dashboard_space = st.empty()

while True:
    with dashboard_space.container():
        try:
            # 1. 도커 DB에서 실제 실시간 태양광 발전 데이터 조회
            df_realtime = get_realtime_data()
            
            # 2. 머신러닝용 과거 조인 데이터 조회 (성적표 대조용)
            df_ml = ms.load_joined()
            
            current_time = time.strftime('%Y-%m-%d %H:%M:%S')
            last_val = f"{df_realtime['power_kw'].iloc[-1]:.2f} kW" if not df_realtime.empty else "0.00 kW"
            
            st.success(f"✅ 도커 MySQL 연동 성공! | 🔄 관제탑 갱신 시각: {current_time} | 🟢 COM5 장치 유입 전력: {last_val}")
        except Exception as e:
            st.error(f"❌ 데이터 로드 실패: {e}")
            st.info("💡 DB 테이블의 컬럼 구조를 매칭하는 중입니다. 잠시만 기다리시거나 수집기가 실행 중인지 확인하세요.")
            time.sleep(3)
            continue

        # 대시보드 화면 분할 (그래프 2 : 성적표 1)
        col1, col2 = st.columns([2, 1])

        with col1:
            st.subheader("📊 실제 실시간 태양광 발전량 트렌드 (COM5 장치)")
            if not df_realtime.empty:
                fig = go.Figure()
                fig.add_trace(go.Scatter(
                    x=df_realtime.index, 
                    y=df_realtime['power_kw'], 
                    name='실시간 발전량 (power_kw)', 
                    line=dict(color='#FFCC00', width=3)
                ))
                fig.update_layout(
                    template="plotly_dark",
                    xaxis_title="수집 시각 (Time)",
                    yaxis_title="발전량 (kW)",
                    margin=dict(l=20, r=20, t=20, b=20)
                )
                st.plotly_chart(fig, use_container_width=True, key=f"rt_chart_{int(time.time())}")
            else:
                st.info("📥 유입되는 실시간 발전 데이터가 아직 없습니다. 수집기(collect_rp2040_modbus.py)를 가동하세요.")

        with col2:
            st.subheader("🤖 AI 모델 평가 지표 (과거 이력 기준)")
            base_p = Path("metrics_baseline.json")
            lstm_p = Path("metrics_lstm.json")
            
            if base_p.exists() and lstm_p.exists():
                base = json.loads(base_p.read_text(encoding="utf-8"))
                lstm = json.loads(lstm_p.read_text(encoding="utf-8"))
                
                metric_data = {
                    "평가 지표": ["test MAE (오차)", "test RMSE (오차)", "test R² (정확도)"],
                    "비교군 (Baseline)": [f"{base['mae_kw']:.4f}", f"{base['rmse_kw']:.4f}", f"{base['r2']:.4f}"],
                    "실험군 (LSTM)": [f"{lstm['mae_kw']:.4f}", f"{lstm['rmse_kw']:.4f}", f"{lstm['r2']:.4f}"]
                }
                st.table(pd.DataFrame(metric_data))
            else:
                st.warning("⚠️ 성적표 파일이 고립되었습니다.")

        # 최하단 데이터 원본 그리드 표출
        st.subheader("📋 실시간 유입 데이터 레코드 명세 (최신 5개 행)")
        if not df_realtime.empty:
            st.dataframe(df_realtime.tail(5).sort_index(ascending=False), use_container_width=True)
            
    # 3초 주기로 화면 갱신
    time.sleep(3)