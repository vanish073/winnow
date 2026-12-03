# ml/

Detector training, export and quantization. It runs on Google Colab's free GPU (Kaggle as backup); see
`docs/PLAN.md` S3-S4.

Rules that keep runs reproducible on free GPUs:
- Copy datasets to `/content` as a zip. Don't train straight from Drive.
- Save checkpoints to Drive every epoch and resume with `resume=True` after a disconnect.
- Pin package versions in the notebook's first cell and set seeds.
- The class mapping lives in `ml/classes.yaml` and is shared with `eval/`.
