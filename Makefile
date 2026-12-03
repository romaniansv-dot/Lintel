# Lintel Windows is the default. Original macOS sources are retained, not linked.
.DEFAULT_GOAL := help
.PHONY: help all ios-lib test test-core test-portable check clean
help:
	@printf 'Lintel Windows\n  make all           Apple Silicon macOS runner\n  make ios-lib       iOS static engine\n  make test          portable regressions + source checks\n  make test-core     ARM64 JIT/MMU tests (Apple Silicon Mac)\n  make check         source and configuration checks\nSee README.md for the iOS build and setup.\n'
all ios-lib test-core clean:
	$(MAKE) -C windows $@
test-portable:
	python3 windows/tests/test_graphics.py
	python3 windows/tests/test_sparse.py
	python3 windows/tests/test_downloads.py
	python3 windows/tests/test_cloud_pack.py
	python3 windows/tests/test_iso_relay.py
check:
	python3 windows/scripts/check_project.py
test: test-portable check
