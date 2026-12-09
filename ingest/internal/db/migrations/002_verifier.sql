-- S11 (docs/VERIFIER.md): edge configs, verification jobs and results, alerts, hard examples.
CREATE TABLE edge_configs (
    version    integer PRIMARY KEY CHECK (version > 0),
    body       jsonb NOT NULL CHECK (jsonb_typeof(body -> 'clip_threshold') = 'number'),
    reason     text NOT NULL,
    created_at timestamptz NOT NULL DEFAULT now()
);
-- The S7 operating point (eval/results/nexar-tune.json), the edge's built-in default.
INSERT INTO edge_configs (version, body, reason)
VALUES (1, '{"clip_threshold": 0.393624}', 'S7 operating point: Recall@5% on the Nexar tune split');

-- The config the clip was cut under (meta "config"); NULL for clips from edges before S11.
ALTER TABLE clips ADD COLUMN config_version integer REFERENCES edge_configs (version);

CREATE TABLE verify_jobs (
    clip_id      text PRIMARY KEY REFERENCES clips (id) ON DELETE CASCADE,
    state        text NOT NULL DEFAULT 'queued' CHECK (state IN ('queued', 'running', 'done', 'failed')),
    attempts     integer NOT NULL DEFAULT 0,
    locked_until timestamptz,
    last_error   text,
    created_at   timestamptz NOT NULL DEFAULT now(),
    finished_at  timestamptz
);
CREATE INDEX verify_jobs_open ON verify_jobs (state) WHERE state IN ('queued', 'running');
INSERT INTO verify_jobs (clip_id) SELECT id FROM clips;

CREATE TABLE verifications (
    clip_id        text PRIMARY KEY REFERENCES clips (id) ON DELETE CASCADE,
    model_sha256   text NOT NULL,
    detect_fps     double precision NOT NULL,
    frames         integer NOT NULL,
    score          double precision NOT NULL,
    threshold      double precision NOT NULL,
    config_version integer NOT NULL REFERENCES edge_configs (version),
    verdict        text NOT NULL CHECK (verdict IN ('confirmed', 'rejected')),
    events         jsonb NOT NULL DEFAULT '[]',
    run_ms         integer NOT NULL,
    verified_at    timestamptz NOT NULL DEFAULT now()
);

CREATE TABLE alerts (
    id         bigserial PRIMARY KEY,
    clip_id    text NOT NULL REFERENCES clips (id) ON DELETE CASCADE,
    kind       text NOT NULL CHECK (kind IN ('driver', 'confirmed')),
    vehicle    text NOT NULL,
    created_at timestamptz NOT NULL DEFAULT clock_timestamp(),
    UNIQUE (clip_id, kind)
);

CREATE TABLE hard_examples (
    clip_id    text PRIMARY KEY REFERENCES clips (id) ON DELETE CASCADE,
    reason     text NOT NULL CHECK (reason IN ('rejected', 'driver_unconfirmed')),
    labels_key text NOT NULL,
    created_at timestamptz NOT NULL DEFAULT now()
);
