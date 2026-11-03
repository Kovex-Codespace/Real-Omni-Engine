# Real Omni Engine (ROE) — v0.1 Foundation

> **Motto:** Less Bloat. More Graphics.

## クレート構成
- engine/ (roe-engine): 3D数学演算（glam）、Transform、GameObject、Scene（.roscene入出力）。
- omniscript/ (omniscript): 自然言語風スクリプトからRustコードを生成するネイティブトランスパイルコンパイラ。
- editor/ (roe-editor): egui/eframeによるHierarchy、Inspector、2D/3D Viewport、Asset Browserを備えた統合エディター。

## ビルドとテストの実行方法
    cd roe-rust
    cargo check --workspace
    cargo test --workspace
    cargo run -p roe-editor
