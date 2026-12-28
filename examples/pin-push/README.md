# 箱押しピン倒し (Pin Push)

Real Omni Engine だけで遊べる小さい証明ゲームです。青い箱を動かして、
積んである6個の色付きボールを全部崩してください。

## 遊び方

1. ROEエディタでこのフォルダ (`examples/pin-push`) を開く
2. 再生ボタンを押す
3. WASDで移動、Spaceでジャンプ
4. 停止で元の配置に戻る

CLIでも確認できます:

```sh
roe check examples/pin-push/Scenes/MainScene.roe.scene.json --project examples/pin-push
roe run examples/pin-push/Scenes/MainScene.roe.scene.json --project examples/pin-push
```

## 勝ちの目安

ボールが最初の位置から横に1m以上動くか、0.75m以上落ちたら
「倒れた」と数えます。6個全部倒れたら勝ちです。

今はスクリプトがまだ接続されていないため、画面に勝ち表示は出ません。
判定の数字は `engine/tests/sample_pin_game_tests.cpp` で確認しています
(Dキーを押し続けると6/6倒れることをテスト済み)。

## 中身

- `project.roe.json` — プロジェクトの目印
- `Scenes/MainScene.roe.scene.json` — 床、壁、プレイヤーの箱、ボール6個
- `Assets/` `Scripts/` — 今は空 (素材もスクリプトも使っていません)
