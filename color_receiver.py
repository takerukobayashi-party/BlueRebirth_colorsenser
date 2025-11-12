#!/usr/bin/env python3
"""
M5Stack Color Sensor Data Receiver
UDPで送信されるカラーセンサーデータを受信・表示するプログラム
"""

import socket
import sys
from datetime import datetime
from typing import List, Optional

# 色インデックスから色名へのマッピング
COLOR_MAP = {
    0: "None",
    1: "Red",
    2: "Green",
    3: "Blue",
    4: "Yellow",
    5: "Purple",
    6: "Gray"
}

# ターミナルカラーコード
COLORS = {
    "None": "\033[37m",      # White
    "Red": "\033[91m",       # Bright Red
    "Green": "\033[92m",     # Bright Green
    "Blue": "\033[94m",      # Bright Blue
    "Yellow": "\033[93m",    # Bright Yellow
    "Purple": "\033[95m",    # Bright Magenta
    "Gray": "\033[90m",      # Bright Black (Gray)
    "RESET": "\033[0m"       # Reset
}


class ColorSensorReceiver:
    """M5Stackカラーセンサーデータ受信クラス"""

    def __init__(self, host: str = "192.168.0.70", port: int = 7001):
        """
        Args:
            host: 受信するIPアドレス
            port: 受信するポート番号
        """
        self.host = host
        self.port = port
        self.sock = None
        self.packet_count = 0

    def start(self):
        """UDP受信を開始"""
        try:
            # UDPソケット作成
            self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            self.sock.bind((self.host, self.port))

            print(f"カラーセンサーデータ受信開始")
            print(f"待ち受けアドレス: {self.host}:{self.port}")
            print(f"終了するには Ctrl+C を押してください\n")
            print("-" * 80)

            while True:
                # データ受信
                data, addr = self.sock.recvfrom(1024)
                self.packet_count += 1

                # データ処理
                self.process_data(data.decode('utf-8'), addr)

        except KeyboardInterrupt:
            print("\n\nプログラムを終了します")
            print(f"受信パケット数: {self.packet_count}")
        except Exception as e:
            print(f"エラー: {e}", file=sys.stderr)
        finally:
            if self.sock:
                self.sock.close()

    def process_data(self, data: str, addr: tuple):
        """
        受信データを処理して表示

        Args:
            data: 受信したCSVデータ（例: "1, 2, 3, 0, 5, 6"）
            addr: 送信元アドレス
        """
        try:
            # CSVパース
            values = [int(v.strip()) for v in data.split(',')]

            if len(values) != 6:
                print(f"警告: データ長が不正です (期待: 6, 実際: {len(values)})")
                return

            # 色名に変換
            colors = [COLOR_MAP.get(v, "Unknown") for v in values]

            # タイムスタンプ
            timestamp = datetime.now().strftime("%H:%M:%S.%f")[:-3]

            # 表示
            self.display_colors(timestamp, values, colors, addr)

        except Exception as e:
            print(f"データ処理エラー: {e} (データ: {data})")

    def display_colors(self, timestamp: str, values: List[int], colors: List[str], addr: tuple):
        """
        カラーデータを整形して表示

        Args:
            timestamp: タイムスタンプ
            values: 色インデックスリスト
            colors: 色名リスト
            addr: 送信元アドレス
        """
        # ヘッダー情報
        header = f"[{timestamp}] #{self.packet_count:06d} from {addr[0]}:{addr[1]}"
        print(header)

        # センサーデータ（カラー表示付き）
        sensor_line = ""
        for i, (val, color_name) in enumerate(zip(values, colors)):
            color_code = COLORS.get(color_name, COLORS["RESET"])
            sensor_line += f"S{i+1}: {color_code}{color_name:7s}{COLORS['RESET']} ({val})  "

        print(sensor_line)
        print("-" * 80)

    def display_simple(self, timestamp: str, values: List[int], colors: List[str]):
        """
        シンプルな1行表示

        Args:
            timestamp: タイムスタンプ
            values: 色インデックスリスト
            colors: 色名リスト
        """
        color_str = ", ".join([f"{c}({v})" for v, c in zip(values, colors)])
        print(f"[{timestamp}] {color_str}")


def main():
    """メイン関数"""
    # IPアドレスとポートの設定
    # M5Stackの送信先に合わせる（m5core_color_mux.ino:16-17）
    HOST = "192.168.0.70"  # 受信するPC側のIPアドレス
    PORT = 7001

    # コマンドライン引数でIPとポートを上書き可能
    if len(sys.argv) > 1:
        HOST = sys.argv[1]
    if len(sys.argv) > 2:
        PORT = int(sys.argv[2])

    # 受信開始
    receiver = ColorSensorReceiver(HOST, PORT)
    receiver.start()


if __name__ == "__main__":
    main()
