import json
import torch
import torch.nn as nn
import torch.optim as optim
from torch.utils.data import DataLoader, TensorDataset
from sklearn.metrics import mean_absolute_error, mean_squared_error, r2_score
import ml_shared as ms

class WeatherPowerLSTM(nn.Module):
    def __init__(self, input_dim: int, hidden_dim: int = 32, num_layers: int = 1):
        super().__init__()
        self.lstm = nn.LSTM(input_dim, hidden_dim, num_layers, batch_first=True)
        self.fc = nn.Linear(hidden_dim, 1)

    def forward(self, x):
        out, _ = self.lstm(x)
        return self.fc(out[:, -1, :]).squeeze(-1)

def main():
    df = ms.load_joined()
    ms.require_rows(df, min_rows=100)

    xs, ys, scaler = ms.make_sequences(df, seq_len=ms.SEQ_LEN)
    idx = ms.split_index(len(xs), ms.TEST_RATIO)

    X_train, y_train = xs[:idx], ys[:idx]
    X_test, y_test = xs[idx:], ys[idx:]

    t_X_train = torch.tensor(X_train, dtype=torch.float32)
    t_y_train = torch.tensor(y_train, dtype=torch.float32)
    t_X_test = torch.tensor(X_test, dtype=torch.float32)

    train_loader = DataLoader(TensorDataset(t_X_train, t_y_train), batch_size=32, shuffle=True)
    model = WeatherPowerLSTM(input_dim=len(ms.FEATURES))
    criterion = nn.MSELoss()
    optimizer = optim.Adam(model.parameters(), lr=0.01)

    model.train()
    for epoch in range(15):
        for bx, by in train_loader:
            optimizer.zero_grad()
            loss = criterion(model(bx), by)
            loss.backward()
            optimizer.step()

    model.eval()
    with torch.no_grad():
        pred_scaled = model(t_X_test).numpy()

    y_test_raw = ms.inverse_power_kw(scaler, y_test)
    pred_raw = ms.inverse_power_kw(scaler, pred_scaled)

    mae = float(mean_absolute_error(y_test_raw, pred_raw))
    rmse = float(mean_squared_error(y_test_raw, pred_raw) ** 0.5)
    r2 = float(r2_score(y_test_raw, pred_raw))

    print(f"[INFO] LSTM 학습 완료 (행 수: {len(xs)})")
    print(f"  test MAE  (kW): {mae:.4f}")
    print(f"  test RMSE (kW): {rmse:.4f}")
    print(f"  test R²:        {r2:.4f}")

    ms.METRICS_PATH.with_name("metrics_lstm.json").write_text(
        json.dumps({"mae_kw": mae, "rmse_kw": rmse, "r2": r2}, indent=2), encoding="utf-8"
    )
    print(f"  (저장) metrics_lstm.json")

if __name__ == "__main__":
    main()