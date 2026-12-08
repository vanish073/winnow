-- S10 (docs/INGEST.md section 2): uploads, their chunks, finished clips, events and track summaries.
CREATE TABLE uploads (
    id           text PRIMARY KEY CHECK (id ~ '^[0-9a-f]{64}$'),
    length       bigint NOT NULL CHECK (length > 0),
    "offset"     bigint NOT NULL DEFAULT 0 CHECK ("offset" >= 0 AND "offset" <= length),
    complete     boolean NOT NULL DEFAULT false,
    meta         jsonb,
    created_at   timestamptz NOT NULL DEFAULT now(),
    completed_at timestamptz
);

CREATE TABLE upload_chunks (
    upload_id text NOT NULL REFERENCES uploads (id) ON DELETE CASCADE,
    "offset"  bigint NOT NULL CHECK ("offset" >= 0),
    length    integer NOT NULL CHECK (length > 0),
    PRIMARY KEY (upload_id, "offset")
);

CREATE TABLE clips (
    id          text PRIMARY KEY REFERENCES uploads (id),
    vehicle     text NOT NULL,
    drive       text NOT NULL DEFAULT '',
    object_key  text NOT NULL,
    bytes       bigint NOT NULL CHECK (bytes > 0),
    media_start double precision,
    media_end   double precision,
    triggers    double precision[] NOT NULL DEFAULT '{}',
    value       double precision,
    button      boolean NOT NULL DEFAULT false,
    created_at  timestamptz NOT NULL DEFAULT now()
);
CREATE INDEX clips_vehicle_created ON clips (vehicle, created_at DESC);

CREATE TABLE events (
    clip_id text NOT NULL REFERENCES clips (id) ON DELETE CASCADE,
    idx     integer NOT NULL,
    type    text NOT NULL,
    track   integer NOT NULL,
    class   text NOT NULL,
    t_start double precision NOT NULL,
    t_end   double precision NOT NULL,
    peak_t  double precision NOT NULL,
    peak    double precision NOT NULL,
    PRIMARY KEY (clip_id, idx)
);

CREATE TABLE track_summaries (
    clip_id  text NOT NULL REFERENCES clips (id) ON DELETE CASCADE,
    track    integer NOT NULL,
    class    text NOT NULL,
    first_t  double precision NOT NULL,
    last_t   double precision NOT NULL,
    frames   integer NOT NULL,
    max_risk double precision NOT NULL,
    PRIMARY KEY (clip_id, track)
);
