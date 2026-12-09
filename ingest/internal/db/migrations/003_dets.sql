-- S12: the verifier's detections for every verified clip, for the dashboard's overlays (docs/DASHBOARD.md 3).
ALTER TABLE verifications ADD COLUMN dets_key text;
CREATE INDEX clips_created ON clips (created_at DESC, id DESC);
