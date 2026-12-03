# Data and model licences

Checked 2026-12-03. Check again before publishing anything that contains third-party data.

| Source | Licence / terms | Access | What we may do | Status |
|---|---|---|---|---|
| **Nexar collision prediction** (1,500 clips) | Nexar Open Data License: free use with attribution. Prohibits resale, re-identifying people or vehicles, weapons development, and use in systems intended to cause harm. | Hugging Face, `empiricearth/nexar_collision_prediction` (moved from `nexar-ai/...`). Gated: accept the licence and access is granted automatically. | Evaluate on it, cite it. Don't redistribute the clips; the benchmark release refers to them by id. Read the LICENSE file in the repo before the first download. | Usable |
| **DoTA** (4,677 clips) | **Not yet checked.** | Through the authors' GitHub (videos come from YouTube). | Assume evaluate-and-cite only until checked. | Check in S2 |
| **IDD** (IIIT Hyderabad) | No public licence text. Described as open for research. Downloads need a login on the IDD/INSAAN site. Contact: idd@iiit.ac.in. | Free registration. Use the **IDD Detection** package (boxes: 31,569 train / 10,225 val; test labels not public), not the 10k-image Segmentation set the brief mentions. | Train and evaluate. Don't redistribute images. State the training data when releasing weights. | Register now |
| **UVH-26** (IISc) | **CC-BY-4.0** (official dataset card). Companion models are Apache-2.0, built on AGPL-3.0 YOLO. | Hugging Face `iisc-aim/UVH-26`, not gated. About **90 GB**: download a class-balanced subset only. | Train with attribution. | Usable |
| **DriveIndia** (IIT Hyderabad) | EULA; academic, non-commercial. | Meant to be on the TiHAN-IITH data portal. A live download page could not be confirmed. | — | **Don't plan around it** |
| **Ultralytics YOLO** (detector code and base weights) | AGPL-3.0 | pip | That's why this repository is AGPL-3.0. | Usable |
| **Own footage** | To be released by us (proposed: CC-BY-NC-4.0 for blurred video, CC-BY-4.0 for labels and logs). | — | Only blurred video, never raw. | Decide at S15 |

## Sources
- Nexar dataset card: https://huggingface.co/datasets/empiricearth/nexar_collision_prediction
- Nexar paper: https://arxiv.org/abs/2503.03848
- IDD: https://insaan.iiit.ac.in/ and https://cvit.iiit.ac.in/ncvpripg19/idd-challenge/
- UVH-26: https://huggingface.co/datasets/iisc-aim/UVH-26 and https://www.iisc.ac.in/events/aim-iisc-announces-public-release-of-uvh-26-dataset-and-vision-models-for-indian-urban-traffic/
- DriveIndia: https://arxiv.org/abs/2507.19912 and https://tihan.iith.ac.in/
