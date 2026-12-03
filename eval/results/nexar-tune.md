# nexar / tune

Spec 1.1, commit `5afd872`, 2026-12-03. 459 videos, 225 events.

| Method | Recall@0.01 | Recall@0.02 | Recall@0.05 | Recall@0.1 | AUC@0.1 |
|---|---|---|---|---|---|
| upload_all | 0.000 | 0.000 | 0.000 | 0.000 | 0.000 |
| random | 0.015 | 0.032 | 0.082 | 0.164 | 0.067 |
| frame_diff | 0.000 [0.000, 0.014] | 0.009 [0.000, 0.022] | 0.049 [0.022, 0.079] | 0.071 [0.041, 0.132] | 0.042 [0.024, 0.060] |

Brackets: 95% bootstrap interval over videos (SPEC 9). Random: mean over 100 seeds; its seed interval is in the JSON.

## All points

| Method | Knob | Bytes fraction | Recall |
|---|---|---|---|
| upload_all |  | 1.0000 | 1.000 |
| random | 0.005 | 0.0045 | 0.007 |
| random | 0.01 | 0.0091 | 0.015 |
| random | 0.02 | 0.0194 | 0.032 |
| random | 0.03 | 0.0295 | 0.049 |
| random | 0.05 | 0.0494 | 0.082 |
| random | 0.075 | 0.0744 | 0.123 |
| random | 0.1 | 0.0994 | 0.164 |
| random | 0.15 | 0.1495 | 0.242 |
| random | 0.2 | 0.1995 | 0.318 |
| random | 0.3 | 0.2995 | 0.465 |
| random | 0.5 | 0.4996 | 0.716 |
| random | 0.75 | 0.7497 | 0.916 |
| frame_diff | 11.0488 | 0.8425 | 0.933 |
| frame_diff | 11.609 | 0.8265 | 0.929 |
| frame_diff | 12.1895 | 0.8200 | 0.929 |
| frame_diff | 12.7274 | 0.8048 | 0.911 |
| frame_diff | 13.3106 | 0.7945 | 0.911 |
| frame_diff | 13.8519 | 0.7818 | 0.898 |
| frame_diff | 14.449 | 0.7737 | 0.889 |
| frame_diff | 15.0456 | 0.7525 | 0.862 |
| frame_diff | 15.6967 | 0.7368 | 0.853 |
| frame_diff | 16.3712 | 0.7147 | 0.831 |
| frame_diff | 17.0576 | 0.6872 | 0.809 |
| frame_diff | 17.8202 | 0.6651 | 0.796 |
| frame_diff | 18.6248 | 0.6489 | 0.769 |
| frame_diff | 19.4988 | 0.6121 | 0.711 |
| frame_diff | 20.4675 | 0.5823 | 0.698 |
| frame_diff | 21.6578 | 0.5367 | 0.658 |
| frame_diff | 23.0327 | 0.4791 | 0.587 |
| frame_diff | 24.8206 | 0.4131 | 0.520 |
| frame_diff | 27.2895 | 0.3333 | 0.422 |
| frame_diff | 31.7908 | 0.2272 | 0.280 |
| frame_diff | 33.272 | 0.1971 | 0.240 |
| frame_diff | 39.0169 | 0.1133 | 0.138 |
| frame_diff | 45.3729 | 0.0637 | 0.071 |
| frame_diff | 56.2208 | 0.0348 | 0.049 |
| frame_diff | 65.0212 | 0.0193 | 0.009 |
| frame_diff | 75.3354 | 0.0113 | 0.009 |
| frame_diff | 91.2921 | 0.0030 | 0.000 |
