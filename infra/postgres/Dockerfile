# Multi-arch PostGIS: the upstream postgis/postgis image is amd64-only,
# and the free cloud VM is arm64. PGDG apt packages exist for both.
FROM postgres:18
RUN apt-get update \
 && apt-get install -y --no-install-recommends postgresql-18-postgis-3 postgresql-18-postgis-3-scripts \
 && rm -rf /var/lib/apt/lists/*
COPY init/ /docker-entrypoint-initdb.d/
