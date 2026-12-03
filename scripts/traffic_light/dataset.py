from pathlib import Path

import open_clip
import torch
from datasets import ClassLabel, Dataset, Features, Image as HFImage, Value
from huggingface_hub import hf_hub_download
from PIL import Image
from mobileclip.modules.common.mobileone import reparameterize_model


DATASET_DIR = Path(__file__).parent / "dataset"
OUTPUT_PATH = Path(__file__).parent / "dataset.parquet"
MODEL_NAME = "MobileCLIP2-S4"
CLASSES = [
    "red traffic light",
    "yellow traffic light",
    "green traffic light",
    "state not visible",
]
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
    text = tokenizer(CLASSES).to(DEVICE)
    text_features = model.encode_text(text)
    text_features /= text_features.norm(dim=-1, keepdim=True)


def generate_examples():
    for image_path in image_paths:
        try:
            yolo_confidence = float(image_path.stem.rsplit("-", 1)[-1].replace("_", "."))
        except ValueError as error:
            raise ValueError(
                f"Cannot read YOLO confidence from filename: {image_path.name}"
            ) from error

        with Image.open(image_path) as image:
            image_tensor = preprocess(image.convert("RGB")).unsqueeze(0).to(DEVICE)

        with torch.no_grad():
            image_features = model.encode_image(image_tensor)
            image_features /= image_features.norm(dim=-1, keepdim=True)
            similarities = 100.0 * image_features @ text_features.T
            probabilities = similarities.softmax(dim=-1)
            label = int(probabilities.argmax(dim=-1).item())
            label_confidence = float(probabilities[0, label].item())

        yield {
            "image": {"path": image_path.name, "bytes": image_path.read_bytes()},
            "label": label,
            "label_confidence": label_confidence,
            "yolo_confidence": yolo_confidence,
        }


features = Features({
    "image": HFImage(),
    "label": ClassLabel(names=CLASSES),
    "label_confidence": Value("float32"),
    "yolo_confidence": Value("float32"),
})

dataset = Dataset.from_generator(generate_examples, features=features)
dataset.to_parquet(str(OUTPUT_PATH))

print(f"Saved {len(dataset)} images to {OUTPUT_PATH}")