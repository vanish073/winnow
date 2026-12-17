# One entry point for every part. `make test` mirrors CI.
SHELL := /bin/bash
export PATH := $(HOME)/.local/go/bin:$(PATH)
COMPOSE := docker compose -f infra/docker-compose.yml

.PHONY: test test-edge test-ingest test-eval test-ml test-web stack-up stack-down stack-check demo demo-down demo-snapshot clean

test: test-edge test-ingest test-eval test-ml test-web stack-check

test-edge:
	cmake -S edge -B edge/build -DCMAKE_BUILD_TYPE=Debug -DWINNOW_SANITIZE=ON
	cmake --build edge/build -j
	ctest --test-dir edge/build --output-on-failure

test-ingest:
	cd ingest && test -z "$$(gofmt -l .)" && go vet ./... && go test -race -count=1 ./...

test-eval:
	cd eval && { [ -d .venv ] || uv venv -q .venv --python 3.12; } \
	  && uv pip install -q --python .venv/bin/python -e '.[test]' && .venv/bin/python -m pytest -q

test-ml:
	cd ml && { [ -d .venv ] || uv venv -q .venv --python 3.12; } \
	  && uv pip install -q --python .venv/bin/python -e '.[test]' && .venv/bin/python -m pytest -q

test-web:
	cd web && npm ci --silent && npx ng test --watch=false && npx ng build

stack-up:
	$(COMPOSE) up -d --build --wait

stack-down:
	$(COMPOSE) down

stack-check: stack-up
	$(COMPOSE) exec -T postgres psql -U winnow -d winnow -tAc "select postgis_version();"
	curl -fsS -o /dev/null http://127.0.0.1:8333/healthz && echo "s3 ok"
	cd ingest && WINNOW_TEST_PG=postgres://winnow:winnow-dev@127.0.0.1:5432/winnow WINNOW_TEST_S3=127.0.0.1:8333 \
	  go test -race -count=1 ./internal/testenv/ ./internal/upload/ ./internal/verify/ ./internal/clips/

# The whole stack from a fresh clone, filled from the demo snapshot (docs/RELEASE.md section 4).
# Needs Docker, make, curl and sha256sum. The dashboard is on http://localhost:8090.
DEMO_DIR := $(CURDIR)/.demo/snapshot
DEMO_VERSION := $(shell git rev-parse --short HEAD 2>/dev/null || echo dev)
DEMO_COMPOSE := WINNOW_DEMO_SNAPSHOT=$(DEMO_DIR) WINNOW_VERSION=$(DEMO_VERSION) docker compose -f infra/demo/compose.yml
demo:
	tools/demo/fetch.sh $(DEMO_DIR)
	$(DEMO_COMPOSE) down -v --remove-orphans
	$(DEMO_COMPOSE) up -d --build
	@for i in $$(seq 180); do \
	  curl -fsS -o /dev/null http://127.0.0.1:8090/healthz 2>/dev/null && break; \
	  code=$$($(DEMO_COMPOSE) ps -a --format '{{.ExitCode}}' load 2>/dev/null); \
	  if [ -n "$$code" ] && [ "$$code" != 0 ]; then $(DEMO_COMPOSE) logs load; echo "make demo: loading the snapshot failed"; exit 1; fi; \
	  sleep 1; done
	@curl -fsS -o /dev/null http://127.0.0.1:8090/healthz || { $(DEMO_COMPOSE) logs; echo "make demo: the stack did not come up"; exit 1; }
	@$(DEMO_COMPOSE) logs --no-log-prefix load | grep -E "imported|already loaded"
	@echo "Winnow demo: http://localhost:8090   (stop it with: make demo-down)"

demo-down:
	$(DEMO_COMPOSE) down -v --remove-orphans

# The dashboard's demo mode (docs/SEARCH.md section 6): copy an exported snapshot, from the M5 data run
# (eval/winnow_eval/demo_run.py, <work>/snapshot), into the build. web/public/demo is gitignored.
demo-snapshot:
	@test -n "$(SNAPSHOT)" || { echo "usage: make demo-snapshot SNAPSHOT=<demo_run work>/snapshot"; exit 2; }
	@test -f "$(SNAPSHOT)/clips.json" && test -f "$(SNAPSHOT)/search.json" || { echo "$(SNAPSHOT) is not a snapshot"; exit 2; }
	rm -rf web/public/demo
	cp -r "$(SNAPSHOT)" web/public/demo
	@echo "web/public/demo: $$(ls web/public/demo/clips/*.mp4 | wc -l) clips; rebuild the web app to bundle it"

clean:
	rm -rf edge/build web/dist
