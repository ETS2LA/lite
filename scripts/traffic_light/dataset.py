from contextlib import nullcontext
from datasets import ClassLabel, Dataset, Features, Image as HFImage, Value
from mobileclip.modules.common.mobileone import reparameterize_model
from huggingface_hub import hf_hub_download
from pathlib import Path
from PIL import Image
import open_clip
from safetensors.torch import load_file
from sam3 import build_sam3_image_model
from sam3.model.sam3_image_processor import Sam3Processor
import torch


DATASET_DIR = Path(__file__).parent / "dataset"
OUTPUT_PATH = Path(__file__).parent / "dataset.parquet"
CLIP_MODEL_NAME = "MobileCLIP2-S4"
SAM_MODEL_REPO = "1038lab/sam3"
SAM_MODEL_FILENAME = "sam3.safetensors"
SAM_CONFIDENCE_THRESHOLD = 0.35
SAM_PROMPT = "stoplight"
CLASSES = {
    "red traffic light": "red",
    "yellow traffic light": "yellow",
    "green traffic light": "green",
    "state not visible": "none",
}
CLIP_DEVICE = torch.device("cpu")
SAM_DEVICE = torch.device("cuda" if torch.cuda.is_available() else "cpu")


if not DATASET_DIR.exists():
    raise FileNotFoundError(f"Dataset directory not found: {DATASET_DIR}")

image_paths = sorted(DATASET_DIR.glob("*.png"))
if not image_paths:
    raise RuntimeError(f"No PNG images found in {DATASET_DIR}")

clip_model_path = hf_hub_download(
    repo_id="apple/MobileCLIP2-S4",
    filename="mobileclip2_s4.pt",
)

clip_model, _, clip_preprocess = open_clip.create_model_and_transforms(
    CLIP_MODEL_NAME,
    pretrained=clip_model_path,
)
tokenizer = open_clip.get_tokenizer(CLIP_MODEL_NAME)

clip_model.eval()
clip_model = reparameterize_model(clip_model).to(CLIP_DEVICE)

sam_model = build_sam3_image_model(
    device=SAM_DEVICE.type,
    eval_mode=True,
    load_from_HF=False,
)
if SAM_DEVICE.type == "cuda":
    sam_model = sam_model.half().eval()

sam_checkpoint_path = hf_hub_download(
    repo_id=SAM_MODEL_REPO,
    filename=SAM_MODEL_FILENAME,
)
sam_checkpoint = load_file(sam_checkpoint_path, device="cpu")
if any(key.startswith("detector.") for key in sam_checkpoint):
    sam_checkpoint = {
        key.removeprefix("detector."): value
        for key, value in sam_checkpoint.items()
        if key.startswith("detector.")
    }
missing_keys, unexpected_keys = sam_model.load_state_dict(sam_checkpoint, strict=False)
if missing_keys:
    raise RuntimeError(
        f"SAM 3 checkpoint did not load correctly; missing {len(missing_keys)} "
        f"model keys, including: {missing_keys[:3]}"
    )
if unexpected_keys:
    print(f"Warning: ignored {len(unexpected_keys)} unexpected SAM 3 checkpoint keys.")
del sam_checkpoint
sam_model.eval()
sam_processor = Sam3Processor(
    sam_model,
    device=SAM_DEVICE.type,
    confidence_threshold=SAM_CONFIDENCE_THRESHOLD,
)

if SAM_DEVICE.type == "cuda":
    def cast_sam_inputs(module, inputs):
        target_dtype = module.weight.dtype
        return tuple(
            value.to(dtype=target_dtype)
            if isinstance(value, torch.Tensor) and value.is_floating_point()
            else value
            for value in inputs
        )

    for module in sam_model.modules():
        if isinstance(module, torch.nn.Linear):
            module.register_forward_pre_hook(cast_sam_inputs)

with torch.no_grad():
    text = tokenizer(list(CLASSES.keys())).to(CLIP_DEVICE)
    text_features = clip_model.encode_text(text)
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
            image = image.convert("RGB")
            inference_context = (
                torch.autocast("cuda", dtype=torch.float16)
                if SAM_DEVICE.type == "cuda"
                else nullcontext()
            )
            with torch.no_grad(), inference_context:
                state = sam_processor.set_image(image)
                state = sam_processor.set_text_prompt(
                    prompt=SAM_PROMPT,
                    state=state,
                )
                mask = (
                    state["masks"]
                    .detach()
                    .bool()
                    .any(dim=0)
                    .squeeze()
                    .to(torch.uint8)
                    .cpu()
                    .numpy()
                    * 255
                )

            mask_image = Image.fromarray(mask)
            image = Image.composite(image, Image.new("RGB", image.size), mask_image)
            image_tensor = clip_preprocess(image).unsqueeze(0).to(CLIP_DEVICE)

        with torch.no_grad():
            image_features = clip_model.encode_image(image_tensor)
            image_features /= image_features.norm(dim=-1, keepdim=True)
            similarities = 100.0 * image_features @ text_features.T
            probabilities = similarities.softmax(dim=-1)
            label = int(probabilities.argmax(dim=-1).item())
            label_confidence = float(probabilities[0, label].item())

            mask = mask_image

        yield {
            "image": {"path": image_path.name, "bytes": image_path.read_bytes()},
            "mask": {"path": image_path.name, "bytes": mask.tobytes()},
            "label": label,
            "label_confidence": label_confidence,
            "yolo_confidence": yolo_confidence,
        }


features = Features({
    "image": HFImage(),
    "mask": HFImage(),
    "label": ClassLabel(names=list(CLASSES.values())),
    "label_confidence": Value("float32"),
    "yolo_confidence": Value("float32"),
})

dataset = Dataset.from_generator(generate_examples, features=features)
dataset.to_parquet(str(OUTPUT_PATH))

print(f"Saved {len(dataset)} images to {OUTPUT_PATH}")