# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 Chair of EDA, Technical University of Munich

.DEFAULT_GOAL := build

# Machine-local paths and defaults; command-line assignments take precedence.
-include config.mk

VP ?= cv32e40p
MODE ?= rtl
BUILD_DIR ?= build/$(VP)-$(MODE)
BUILD_TYPE ?= Release
BUILD_TESTING ?= ON
# Expand lazily: GNU Make finalizes -j in MAKEFLAGS after reading this file.
# value leaves MAKEOVERRIDES unexpanded, so -j text in variable values is ignored.
# Explicit JOBS wins; a numeric make -jN supplies the default, otherwise use two.
JOBS ?= $(or $(patsubst -j%,%,$(filter -j%,$(value MAKEFLAGS))),2)
CMAKE ?= cmake
CTEST ?= ctest
BENDER ?= bender
PYTHON ?= $(if $(wildcard .venv/bin/python),.venv/bin/python,python3)
CMAKE_ARGS ?=
CTEST_ARGS ?=

# Omit unset paths so CMake retains its normal package discovery and cache.
FIVP_CMAKE_PATHS := SYSTEMC_HOME ETISS_PREFIX VERILATOR_ROOT VRTLMOD_ROOT \
                   CMAKE_PREFIX_PATH BOOST_ROOT hdf5_DIR

.PHONY: help deps configure build test test-python clean

help:
	@printf '%s\n' \
	  'make [build]    Configure and build the selected simulator' \
	  'make configure Configure without compiling' \
	  'make deps      Fetch shared and selected-core Bender sources (also fetched on demand)' \
	  'make test      Build and run CTest serially' \
	  'make test-python  Run Python regressions without building a simulator' \
	  'make clean     Remove compiled outputs using the configured build tool' \
	  '' \
	  'Defaults: VP=cv32e40p MODE=rtl BUILD_TYPE=Release' \
	  'ETISS LLVM JIT: set ENABLE_JIT_LLVM=OFF to omit its optional LLVM/Clang dependencies.' \
	  'Build jobs: explicit JOBS, otherwise make -jN, otherwise 2 (also for bare -j)' \
	  'Build directory: build/<VP>-<MODE> (override with BUILD_DIR)' \
	  'Example: make VP=uquintus MODE=rtl JOBS=2' \
	  'Copy config.mk.example to config.mk for local dependency paths.' \
	  'CMAKE_ARGS and CTEST_ARGS accept additional tool arguments.' \
	  'See README.md and docs/build-configurations.md for prerequisites and profiles.'

deps:
	"$(BENDER)" checkout
	"$(BENDER)" -d "vrtl/$(VP)" checkout

# Always reconfigure so changed Make variables are reflected in the cache.
configure:
	"$(CMAKE)" -S . -B "$(BUILD_DIR)" \
	  -DVP="$(VP)" -DMODE="$(MODE)" \
	  -DCMAKE_BUILD_TYPE="$(BUILD_TYPE)" -DCMAKE_CXX_STANDARD=17 \
	  -DBUILD_TESTING="$(BUILD_TESTING)" \
	  $(if $(ENABLE_JIT_LLVM),-DENABLE_JIT_LLVM:BOOL="$(ENABLE_JIT_LLVM)") \
	  -DFIVP_BENDER_EXECUTABLE="$(shell command -v "$(BENDER)")" \
	  $(foreach var,$(FIVP_CMAKE_PATHS),$(if $($(var)),-D$(var)="$($(var))")) \
	  $(CMAKE_ARGS)

build: configure
	"$(CMAKE)" --build "$(BUILD_DIR)" --config "$(BUILD_TYPE)" --parallel "$(JOBS)"

test: build
	"$(CTEST)" --test-dir "$(BUILD_DIR)" --build-config "$(BUILD_TYPE)" \
	  --output-on-failure --no-tests=error -j1 $(CTEST_ARGS)

test-python:
	MPLBACKEND=Agg "$(PYTHON)" -m unittest discover -s tests -p 'test_*.py'

# Use the generator's clean target, preserving caches, dependencies and results.
clean:
	"$(CMAKE)" --build "$(BUILD_DIR)" --config "$(BUILD_TYPE)" --target clean
