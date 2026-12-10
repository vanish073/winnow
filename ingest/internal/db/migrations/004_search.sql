-- Where and when a clip was recorded, for search and the map (docs/SEARCH.md section 2).
-- PostGIS lives in public; its types and functions are written schema-qualified so that a
-- connection whose search_path is another schema (the stack tests) still finds them.
CREATE EXTENSION IF NOT EXISTS postgis WITH SCHEMA public;

ALTER TABLE clips
    ADD COLUMN recorded_at timestamptz,
    ADD COLUMN recorded_offset_min smallint CHECK (recorded_offset_min BETWEEN -1080 AND 1080),
    ADD COLUMN local_hour smallint CHECK (local_hour BETWEEN 0 AND 23),
    ADD COLUMN location public.geography(Point, 4326),
    ADD COLUMN location_illustrative boolean NOT NULL DEFAULT false;

CREATE INDEX clips_location ON clips USING gist (location);
