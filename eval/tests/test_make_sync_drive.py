import numpy as np

from winnow_eval.make_sync_drive import BLOCK, FPS, H, W, barcode_origins, box_at, read_barcode, render


def test_the_box_moves_at_most_8_px_per_frame_and_stays_clear_of_the_barcodes():
    prev = box_at(0)
    for i in range(1, 60 * FPS):
        b = box_at(i)
        assert max(abs(b[0] - prev[0]), abs(b[1] - prev[1])) <= 8
        assert BLOCK < b[1] and b[3] < H - BLOCK and 0 <= b[0] and b[2] <= W
        prev = b
    assert any(box_at(i) != box_at(i + 1) for i in range(30))


def test_every_index_reads_back_from_both_barcodes():
    bg = np.full((H, W, 3), 100, np.uint8)
    for i in (0, 1, 2, 255, 256, 1799, 65535):
        g = render(i, bg)[:, :, 0]
        for x, y in barcode_origins():
            assert read_barcode(g, x, y) == i


def test_an_ambiguous_block_reads_as_none():
    g = render(5, np.full((H, W, 3), 100, np.uint8))[:, :, 0].copy()
    g[0:BLOCK, 0:BLOCK] = 128
    assert read_barcode(g, 0, 0) is None
