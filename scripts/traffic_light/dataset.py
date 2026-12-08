from pathlib import Path

import open_clip
import torch
from datasets import ClassLabel, Dataset, Features, Image as HFImage, Value
from huggingface_hub import hf_hub_download
from PIL import Image
import numpy as np
import cv2
from mobileclip.modules.common.mobileone import reparameterize_model


DATASET_DIR = Path(__file__).parent / "dataset"
OUTPUT_PATH = Path(__file__).parent / "dataset.parquet"
MODEL_NAME = "MobileCLIP2-S4"
CLASSES = {
    "red traffic light": "red",
    "yellow traffic light": "yellow",
    "green traffic light": "green",
    "state not visible": "none",
}
DEVICE = torch.device("cuda" if torch.cuda.is_available() else "cpu")


if not DATASET_DIR.exists():
    raise FileNotFoundError(f"Dataset directory not found: {DATASET_DIR}")

image_paths = sorted(DATASET_DIR.glob("*.png"))
if not image_paths:
    raise RuntimeError(f"No PNG images found in {DATASET_DIR}")

model_path = hf_hub_download(
    repo_id="apple/MobileCLIP2-S4",
    filename="mobileclip2_s4.pt",
)

model, _, preprocess = open_clip.create_model_and_transforms(
    MODEL_NAME,
    pretrained=model_path,
)
tokenizer = open_clip.get_tokenizer(MODEL_NAME)

model.eval()
model = reparameterize_model(model).to(DEVICE)

with torch.no_grad():
    text = tokenizer(list(CLASSES.keys())).to(DEVICE)
    text_features = model.encode_text(text)
    text_features /= text_features.norm(dim=-1, keepdim=True)


def pixel_color_classification(image):
    image = cv2.cvtColor(image, cv2.COLOR_RGB2BGR)

    lower_red = np.array([0, 0, 200])
    upper_red = np.array([110, 110, 255])
    lower_green = np.array([0, 200, 0])
    upper_green = np.array([230, 255, 150])
    lower_yellow = np.array([50, 170, 200])
    upper_yellow = np.array([170, 240, 255])
    mask_red = cv2.inRange(image, lower_red, upper_red)
    mask_green = cv2.inRange(image, lower_green, upper_green)
    mask_yellow = cv2.inRange(image, lower_yellow, upper_yellow)

    pixel_count = image.shape[0] * image.shape[1]
    red_count = cv2.countNonZero(mask_red)
    green_count = cv2.countNonZero(mask_green)
    yellow_count = cv2.countNonZero(mask_yellow)
    none_threshold = 0.01 * pixel_count

    if red_count > none_threshold and red_count > green_count and red_count > yellow_count:
        return 0
    elif yellow_count > none_threshold and yellow_count > red_count and yellow_count > green_count:
        return 1
    elif green_count > none_threshold and green_count > red_count and green_count > yellow_count:
        return 2
    else:
        return 3


def generate_examples():
    for image_path in image_paths:
        try:
            yolo_confidence = float(image_path.stem.rsplit("-", 1)[-1].replace("_", "."))
        except ValueError as error:
            raise ValueError(
                f"Cannot read YOLO confidence from filename: {image_path.name}"
            ) from error

        with Image.open(image_path) as image:
            image_array = np.asarray(image.convert("RGB"))
            image_tensor = preprocess(image.convert("RGB")).unsqueeze(0).to(DEVICE)

        with torch.no_grad():
            image_features = model.encode_image(image_tensor)
            image_features /= image_features.norm(dim=-1, keepdim=True)
            similarities = 100.0 * image_features @ text_features.T
            probabilities = similarities.softmax(dim=-1)
            label = int(probabilities.argmax(dim=-1).item())
            label_confidence = float(probabilities[0, label].item())
            if label != pixel_color_classification(image_array):
                continue

        yield {
            "image": {"path": image_path.name, "bytes": image_path.read_bytes()},
            "label": label,
            "label_confidence": label_confidence,
            "yolo_confidence": yolo_confidence,
        }


features = Features({
    "image": HFImage(),
    "label": ClassLabel(names=list(CLASSES.values())),
    "label_confidence": Value("float32"),
    "yolo_confidence": Value("float32"),
})

dataset = Dataset.from_generator(generate_examples, features=features)
dataset.to_parquet(str(OUTPUT_PATH))

print(f"Saved {len(dataset)} images to {OUTPUT_PATH}")