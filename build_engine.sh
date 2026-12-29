#!/bin/sh
# Builds the Rust engine into lib/ for this computer and for the 64-bit MPCs. Needs Rust 1.94+ and, for the MPC,
# the aarch64-unknown-linux-gnu standard library. Cargo fetches Gizmo itself.
set -e
cd "$(dirname "$0")"; T=${CARGO_TARGET_DIR:-/tmp/fizmo-target}
cargo build --release --manifest-path engine/Cargo.toml --target-dir "$T"
# Plain ARMv8 on purpose: "cortex-a55" lets the compiler use crypto instructions (pmull) that the MPC One Gen 2 lacks.
RUSTFLAGS="-C target-cpu=generic" cargo build --release --manifest-path engine/Cargo.toml --target-dir "$T" --target aarch64-unknown-linux-gnu
mkdir -p lib; cp "$T/release/libfizmo_engine.a" lib/native.a; cp "$T/aarch64-unknown-linux-gnu/release/libfizmo_engine.a" lib/arm64.a
# 32-bit MPCs (Gen 1)
RUSTFLAGS="-C target-cpu=cortex-a17 -C target-feature=+neon" cargo build --release --manifest-path engine/Cargo.toml --target-dir "$T" --target armv7-unknown-linux-gnueabihf
cp "$T/armv7-unknown-linux-gnueabihf/release/libfizmo_engine.a" lib/arm32.a
