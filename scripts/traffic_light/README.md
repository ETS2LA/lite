## Install dependencies for MobileCLIP
```
cd scripts/traffic_light
git clone https://github.com/apple-aiml-research/ml-mobileclip.git
cd ml-mobileclip
git checkout --detach 48faa0fea4b08d74188b3841771aca6ff2c92852
python -m pip install -e .
git clone https://github.com/mlfoundations/open_clip.git
cd open_clip
git checkout --detach 8480ac990f0eda35fa21a0757188acebb11a36e6
git apply --check ../mobileclip2/open_clip_inference_only.patch
git apply ../mobileclip2/open_clip_inference_only.patch
Copy-Item ../mobileclip2/* ./src/open_clip/ -Recurse -Force
python -m pip install -e .
cd ..
python -m pip install git+https://github.com/huggingface/pytorch-image-models
python -m pip install datasets pyarrow huggingface_hub pillow
cd ..
```