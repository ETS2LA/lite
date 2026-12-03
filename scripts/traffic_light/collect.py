from ultralytics import YOLO
from pathlib import Path
import ets2la_telemetry
import ets2la_capture
import math
import time
import cv2


fps = 1

path = Path(__file__).parent / "yolo26n_2026-09-20_18-29-19-960x540.onnx"
if not Path(path).exists():
    print("Put yolo26n_2026-09-20_18-29-19-960x540.onnx in the same directory as this script and run again.")
    exit()

dataset_dir = Path(__file__).parent / "dataset"
if not dataset_dir.exists():
    dataset_dir.mkdir(parents=True, exist_ok=True)
if any(dataset_dir.iterdir()):
    answer = input(f"{dataset_dir} is not empty. Continue? (y/n): ")
    if answer.lower() != "y":
        exit()

model = YOLO(path, task="detect")

telemetry_reader = ets2la_telemetry.TelemetryReader()
capture = ets2la_capture.FrameReader()

last_position = [0, 0, 0]
last_execution_time = time.perf_counter()

while True:
    current_time = time.perf_counter()
    elapsed_time = current_time - last_execution_time
    if elapsed_time < 1.0 / fps:
        time.sleep((1.0 / fps) - elapsed_time)
    last_execution_time = current_time

    frame = capture.get_frame()
    if frame is None:
        continue
    frame = frame.to_bgr()

    telemetry = telemetry_reader.get_telemetry()
    if telemetry is None:
        continue

    if telemetry.game.paused:
        continue

    position_x = telemetry.truck.world.position.x
    position_y = telemetry.truck.world.position.y
    position_z = telemetry.truck.world.position.z

    if math.sqrt(
        (position_x - last_position[0]) ** 2 +
        (position_y - last_position[1]) ** 2 +
        (position_z - last_position[2]) ** 2
    ) < 1.0:
        continue

    last_position = [position_x, position_y, position_z]

    results = model.predict(
        frame,
        conf=0.1,
        imgsz=(544, 960),
    )

    result_index = 0
    for result in results:
        for box in result.boxes:
            cls_id = int(box.cls[0])

            if cls_id != 3:
                continue

            x1, y1, x2, y2 = map(int, box.xyxy[0])
            cv2.imwrite(
                dataset_dir / (
                    f"{current_time:.2f}".replace(".", "_") +
                    f"-{result_index:04d}" +
                    f"-{box.conf[0]}".replace(".", "_") +
                    ".png"
                ),
                frame[y1:y2, x1:x2]
            )
            result_index += 1