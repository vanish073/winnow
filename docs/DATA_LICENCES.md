# Data and model licences

Checked 2026-12-03. Check again before publishing anything that contains third-party data.

| Source | Licence / terms | Access | What we may do | Status |
|---|---|---|---|---|
| **Nexar collision prediction** (1,500 clips) | Nexar Open Data License: free use with attribution. Prohibits resale, re-identifying people or vehicles, weapons development, and use in systems intended to cause harm. | Hugging Face, `empiricearth/nexar_collision_prediction` (moved from `nexar-ai/...`). Gated: accept the licence and access is granted automatically. | Evaluate, cite. The full LICENSE (read 2026-12-03) **permits redistribution** with the copyright notice and attribution, not for profit. Ethical-use limits: no re-identification, no harmful or weapons systems, no exploitative insurance use. | Usable |
| **DoTA** (4,677 clips) | Code MIT. The data has no separate licence; the authors obtained permission from the YouTube channel owners to share the extracted clips (checked 2026-12-03). | Google Drive: 55 GB of frames at 10 fps (or 5x10 GB + 5 GB parts), from the authors' GitHub README. **Unavailable as of 2026-12-09:** every Drive link returns 404 and access requests on the repo are unanswered; only the annotations (in the repo) are public. | Evaluate and cite. Don't redistribute. Event-dense like Nexar. | Later (S7/S14) |
| **IDD** (IIIT Hyderabad) | **IDD Research Use License (EULA, marked "Temporary")**, shown at download; read 2026-12-03. Non-commercial use only. Cite IDD. No distribution of the data or modified versions. Derivatives allowed if abstract (trained models, annotations without their data). Minimal portions only in research papers, without faces or plates. No identification of people or vehicles. Contact: idd@iiit.ac.in. | Free registration. Use the **IDD Detection** package (boxes: 31,569 train / 10,225 val; test labels not public), not the 10k-image Segmentation set the brief mentions. | Train and evaluate. Don't redistribute images. State the training data when releasing weights. | Register now |
| **IDD Multimodal** (Primary 6.5 GB; Secondary 6.6 GB, Supplement 3.0 GB) | As IDD. | Same login. | Candidate continuous Indian drives (front stereo camera at 15 fps, GPS at 15 Hz, OBD). Publish labels only. | Download Primary for S2 |
| **FGVD** (IIIT-H / IIT-D) | **CC-BY-4.0** (Zenodo record metadata, checked 2026-12-03). | Zenodo record 7488960 (no login) or INSAAN, 2.6 GB. 5,502 images from a car-mounted camera, 24,450 boxes incl. autorickshaws, two-wheelers, trucks. | Optional extra training data. | Optional, S3 |
| **IDD-X** | Check at S14. | Project page idd-x.github.io. 160 GB for the full package. | Its ego-relative "important object" tracks and explanations could serve as independent ground truth, if the front view and annotations can be fetched without the full 160 GB. | Future check |
| **UVH-26** (IISc) | **CC-BY-4.0** (official dataset card). Companion models are Apache-2.0, built on AGPL-3.0 YOLO. | Hugging Face `iisc-aim/UVH-26`, not gated. About **90 GB**: download a class-balanced subset only. | Train with attribution. | Usable |
| **DriveIndia** (IIT Hyderabad) | EULA; academic, non-commercial. | Meant to be on the TiHAN-IITH data portal. A live download page could not be confirmed. | — | **Don't plan around it** |
| **KITTI Tracking** (KIT / Toyota TI; Geiger et al. 2012) | **CC BY-NC-SA 3.0** (stated on the KITTI website; checked 2026-12-04). Non-commercial, attribution, share-alike. | Free registration on cvlibs.net; files from the KITTI download links. Only the left colour images and tracking labels of training sequences 0004, 0011, 0016 and 0017 were fetched (by byte range, not the 15 GB archive). | Evaluate the tracker (S6). Cite KITTI. **Never commit or redistribute** images or labels; results report metrics only. | Used in S6 |
| **UCC 5G production dataset** (Raca, Leahy, Sreenan, Quinlan, MMSys 2020) | Repository licence **GPL-3.0**; the README asks that publications cite the MMSys 2020 paper (checked 2026-12-07). | GitHub `uccmisl/5Gdataset`, one 2.2 MB zip (SHA-256 pinned in `eval/winnow_eval/nettrace.py`). | Network traces for the upload replayer and simulation (S9): the 16 driving file-download traces, downlink throughput used as a **proxy** shape for uplink. Cite. Kept on the data drive, not committed. | Used in S9 |
| **Ultralytics YOLO** (detector code and base weights) | AGPL-3.0 | pip | That's why this repository is AGPL-3.0. | Usable |
| **Own footage** | To be released by us (proposed: CC-BY-NC-4.0 for blurred video, CC-BY-4.0 for labels and logs). | — | Only blurred video, never raw. | Decide at S15 |

## Storing copies in cloud notebooks (Kaggle, Colab, Drive)

| Dataset | Private cloud copy OK? |
|---|---|
| UVH-26, FGVD (CC-BY-4.0) | Yes. Even public copies are allowed with attribution. |
| Nexar | Not needed: it stays on Hugging Face, and the licence's restrictions concern resale and re-identification. |
| KITTI | Not needed: used locally on the laptop's data drive (it is small and only evaluated, not trained on). |
| IDD (all packages) | **Yes, private only and never shared** (no public datasets, no collaborators). Storing a copy for yourself isn't distribution under the EULA. |

## Consequences for what we publish

- **Model weights** fine-tuned on IDD may be released, marked **non-commercial** with an IDD citation.
- **Event labels** on IDD Multimodal may be released (timestamps and frame references only, no images).
- **No IDD or DoTA frames or clips** in the public dashboard demo, README or video. **Nexar clips may be used** with the copyright notice and attribution (faces and plates blurred anyway). Other demo footage must be openly licensed or our own.
- **Plates are located only to blur them**, never read. No person or vehicle identification of any kind.

## Sources
- Nexar dataset card: https://huggingface.co/datasets/empiricearth/nexar_collision_prediction
- Nexar paper: https://arxiv.org/abs/2503.03848
- IDD: https://insaan.iiit.ac.in/ and https://cvit.iiit.ac.in/ncvpripg19/idd-challenge/
- UVH-26: https://huggingface.co/datasets/iisc-aim/UVH-26 and https://www.iisc.ac.in/events/aim-iisc-announces-public-release-of-uvh-26-dataset-and-vision-models-for-indian-urban-traffic/
- DoTA: https://github.com/MoonBlvd/Detection-of-Traffic-Anomaly
- DriveIndia: https://arxiv.org/abs/2507.19912 and https://tihan.iith.ac.in/
- KITTI Tracking: https://www.cvlibs.net/datasets/kitti/eval_tracking.php (licence at the foot of the KITTI pages)
- UCC 5G dataset: https://github.com/uccmisl/5Gdataset
