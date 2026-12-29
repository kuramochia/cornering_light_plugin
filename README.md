# ETS2 / ATS コーナリングライトプラグイン
Euro Truck Simulator 2 / American Truck Simulator で、所定の条件を満たすとウィンカーを出した側、またはハンドルを切った側の路面を連続して照らすプラグインです。

**利用には `cornering_light_plugin.dll` と [cornering_light_plugin.ini](cornering_light_plugin.ini)、コーナリングライト対応 MOD が必要です。** 
DLL は点灯を制御し、MOD は左右の照射用ロケーターとライト定義を提供します。DLL を入れるだけでは、既存のトラックやアクセサリーにライトは追加されません。

> [!IMPORTANT]
> + AI を利用してコーディングしています。
> + 当 Plugin と他の Plugin を組み合わせた場合の動作可否は不明です。保証できません。
> + 対応していないゲームバージョンでは動作しません。
> + 対応環境でも、本プラグインの利用に伴う不具合が発生した場合、修正やサポートは保証できません。
> + ゲーム内部の固定アドレスや構造体オフセットを使っています。危険な実装であると認識し、リスクを許容できる方のみご利用ください。

## 対応環境と導入

対応する ETS2 / ATS の Windows x64 ビルドのみ対象です。ATS での実際の点灯は未検証です。

プラグインはゲーム実行ファイルの SHA-256、PE 情報、フック対象のバイト列を照合し、一致しないビルドではライトを制御しません。
ゲームのバージョン表記が同じでも、実行ファイルが異なる場合は対象外です。

対応ゲームビルドは次のとおりです。

| ゲーム | 対応バージョン |
|---|---|
| ETS2 | 1.62.4.2 |
| ATS | 1.62.3.2 |

1. ゲームを終了します。別の DLL として入れた旧版が残っている場合は、プラグインフォルダーの外へ移します。
2. [Releases](https://github.com/kuramochia/cornering_light_plugin/releases) から最新の `cornering_light_plugin.dll` と [cornering_light_plugin.ini](cornering_light_plugin.ini) を 
   ゲームのインストール先の `bin\win_x64\plugins` に置きます。INI の設定を変更している場合、上書きする際は注意してください。
3. 同じく [Releases](https://github.com/kuramochia/cornering_light_plugin/releases) にある **コーナリングライト対応 MOD** をダウンロードし、MOD フォルダにコピーします。
4. ゲームを起動し、コーナリングライト対応 MOD を MOD マネージャーで有効にして、そのアクセサリーをトラックに装着します。
   同じアクセサリー定義を上書きする別の MOD との併用は避けてください。
5. 暗所で停車し、車両の電源と連動させるライトをオンにして、左右のウィンカーを操作します。
   橙色のウィンカーが消える位相でも照射が続き、ウィンカーを解除するかハザードを入れると消灯します。
   `fade_seconds` を設定した場合は、指定時間をかけて減光します。
   ただし後退時の両側点灯を有効にして後退灯と指定の車両ライトが点灯中は、ハザード中も両側が点灯します。

取り外す場合はアクセサリーを外して MOD を無効にし、ゲームを終了してから DLL を取り除きます。
ゲーム実行中に DLL を交換・削除しないでください。

## 点灯条件と Telemetry SDK

点灯条件の判定には SCS Telemetry SDK が公開している情報を利用します。
電源がオンでハザードがオフのとき、ウィンカーまたは舵角の条件と、それぞれに設定した車両ライトの条件を満たした側が点灯します。
後退時の両側点灯を有効にした場合、後退灯と `[reverse] mode` で選んだ車両ライトの点灯中はハザードに関係なく両側が点灯します。

| 条件 | Telemetry SDK のチャンネル |
|---|---|
| 車両の電源がオン（ACC） | `truck.electric.enabled` |
| ハザードがオフ | `truck.hazard.warning` |
| 対応する側のウィンカーが作動中、または有効にした舵角条件を満たす | `truck.lblinker` / `truck.rblinker`、`truck.speed`、`truck.effective.steering` |
| ウィンカーは `[lighting] mode`、舵角は `[steering] mode` で選んだ車両ライトが点灯中 | `mode=0`: `truck.light.beam.low` または `truck.light.beam.high`。`mode=1`: `truck.light.parking` |
| 後退時の両側点灯が有効で、後退灯と `[reverse] mode` で選んだ車両ライトが点灯中 | `truck.light.reverse`、`mode=0`: `truck.light.beam.low` または `truck.light.beam.high`。`mode=1`: `truck.light.parking` |

ウィンカーは出している状態（レバーの On/Off と同じ）で判定します。
そのためコーナリングライトは点滅しません。一時停止中や、点灯判定に必要なテレメトリを取得できない場合は、プラグインからの点灯要求を解除します。
舵角による点灯はウィンカーと独立しており、両方の条件を満たす場合はそれぞれの側が点灯します。
舵角用のテレメトリを取得できない場合は舵角による要求のみ解除し、ウィンカーの判定は継続します。
後退灯や選んだ車両ライトの状態を取得できない場合も同様に後退による要求のみ解除します。後退ギアの位置ではなく後退灯の実際の状態を使います。

SDK 自体は個別のライトをオン・オフしません。
プラグインがゲーム内の点灯判定に介入し、MOD の識別条件を満たし、かつ運転中の自車のライトと照合できたものだけを切り替えます。
照合できないライトにはゲーム本来の判定を返します。

内部処理の流れは [コーナリングライトプラグインの仕組み](HOW_IT_WORKS.md) を参照してください。

## 対応 MOD について
[Releases](https://github.com/kuramochia/cornering_light_plugin/releases) に **コーナリングライト対応 MOD** を一緒に置いています。
現時点では下記のトラック、バスのロケーターに、コーナリングライトに対応したパーツを用意しています。
これらは ETS2 向けです。ATS では対応する車両用の MOD が別途必要です。

+ ETS2 で [Scania Custom Chrome Parts](https://steamcommunity.com/sharedfiles/filedetails/?id=3469041835) を利用する場合は、この MOD のロードオーダーを [Scania Custom Chrome Parts](https://steamcommunity.com/sharedfiles/filedetails/?id=3469041835) より上に設定してください。
```
ETS2 対象車種：
    トラック(hl_guard)
        ・Scania 2016 S/R
        ・Scania R/Streamline
        ・Volvo FH3 ~ FH6
        ・Mercedes MP3,MP4
        ・DAF XF/XF Euro6/XF 2021/XG/XG+/XD
        ・Iveco Stralis/Hi-Way/S-Way
        ・MAN TGX/TGX Euro6/TGX 2020
        ・Renault Magnum/Premium/T
    バス
        ・MAN Lion's Coach  : f_light
        ・Scania Touring    : f_light
        ・Volvo 9700 DD     : f_light

ATS 対応車種：
    トラック(flag_f_l, flag_f_r)
```

また、独自に対応 MOD を作ることができます。詳細は、[対応 MOD の作り方](#対応-mod-の作り方)を参照してください。

## INI 設定

`cornering_light_plugin.ini` は **DLL と同じフォルダー**に置きます。
以下は各設定の初期値です。`[reverse] mode` と `[steering] mode` は省略すると `[lighting] mode` に従います。

```ini
[lighting]
mode=0
logging=1
fade_seconds=0
;brightness_cd=7200

[reverse]
enabled=0
;mode=0

[steering]
enabled=0
;mode=0
max_speed_kmh=40
on_percent=15
off_percent=5
```

### `[lighting]` 基本設定

| 項目 | 説明 |
|---|---|
| `mode` | ウィンカーによる点灯条件。`0` はロービームまたはハイビーム（初期値）、`1` はスモールライト（車幅灯）。ウィンカー点灯には電源 ON・ハザード OFF が必要です。 |
| `logging` | `0` はプラグインのエラーのみ、`1` はすべてのプラグインログを `game.log.txt` に出力します（初期値）。 |
| `fade_seconds` | 消灯要求後に線形に減光する時間（秒）。小数も指定できます。初期値 `0` は即時消灯です。 |
| `brightness_cd` | 自車のコーナリングライトの diffuse 強度を cd で上書きします。小数を含む `0` 以上の有限値を指定できます。省略時や不正値の場合は MOD の値を使います。 |

`fade_seconds` が 0 より大きい場合、左右は独立して減光し、減光中に再点灯が要求されると直ちに元の明るさに戻ります。減光はハザードや電源を OFF にした後も続きます。一時停止中は残灯時間を進めません。一時停止中は自車を照合できないためゲーム本来の判定に戻り、復帰後に残りの明るさで再開します。

`brightness_cd` は MOD の `setup: candela_hue_saturation` 用です。色味、`specular_color`、マスク、照射角は変更しません。指定時はその強度を基準に減光します。`0` は diffuse 成分のみをゼロにし、`specular_color` の反射は残ります。不正値はエラーを記録します。

### `[reverse]` 後退時の点灯

| 項目 | 説明 |
|---|---|
| `enabled` | `0` は無効（初期値）、`1` は後退時の両側点灯を有効にします。後退灯と選択した車両ライトが点灯中に作動します。 |
| `mode` | 必要な車両ライト。`0` はロービームまたはハイビーム、`1` はスモールライト（車幅灯）。省略時は `[lighting] mode` に従います。 |

後退時の両側点灯はハザード、ウィンカー、舵角には依存しません。不正な値はエラーをログに出し、`enabled` は無効、`mode` は `[lighting] mode` を使います。

### `[steering]` 舵角による点灯

| 項目 | 説明 |
|---|---|
| `enabled` | `0` は無効（初期値）、`1` はウィンカーなしでも舵角による点灯を有効にします。ウィンカーによる点灯には影響しません。 |
| `mode` | 必要な車両ライト。`0` はロービームまたはハイビーム、`1` はスモールライト（車幅灯）。省略時は `[lighting] mode` に従います。 |
| `max_speed_kmh` | 舵角による点灯を許可する上限速度（km/h）。初期値は `40`。前進・後退とも速度の絶対値で判定します。 |
| `on_percent` | 最大舵角に対する点灯開始割合（%）。初期値は `15`。この値以上で点灯します。 |
| `off_percent` | 消灯する舵角の割合（%）。初期値は `5`。この値未満に戻すと消灯します。 |

舵角による点灯には電源 ON・ハザード OFF が必要です。舵角はゲームのシミュレーションに適用される操舵値を使用します。選んだ車両ライトが消えた場合、速度が上限を超えた場合、ハンドルを反対側に切った場合も、その側の舵角による要求を解除します。`off_percent=0` の場合は中立位置でも解除します。角度の間の範囲では直前の点灯状態を維持します。

速度は 0 以上、舵角は `0 <= off_percent < on_percent <= 100` で指定してください。不正な値はエラーをログに出し、`mode` は `[lighting] mode`、その他の設定は初期値を使います。不正な舵角設定は点灯・消灯しきい値の両方を初期値に戻します。

INI は起動時に読み込み、ゲーム実行中もファイルの変更通知を受けた次のフレームで自動的に再読み込みします。一時停止中も再読み込みします。ファイルが保存中などでロックされている場合は、読み取れるまで再試行します。実行中の再読み込み時に不正な値や読み取りエラーがある場合はエラーを記録し、変更全体を適用せず直前の設定を維持します。修正して保存すると再び反映されます。項目を省略すると初期値を使います。

起動時に不正な値がある場合は、これまでどおりエラーを記録して設定ごとの初期値を使います。後退・舵角のテレメトリを登録できなかった場合、その機能を実行中に有効化する設定は適用されず、エラーを記録します。減光中に `fade_seconds` を変更すると、経過済み時間に新しい設定値を適用します。

`logging` はゲーム本体や他のプラグインのログには影響しません。
プラグインのログは `game.log.txt` の `[cornering-light]` で検索できます。
`player vehicle cornering light control active` は制御開始、`state=` は SDK の入力と点灯要求、
`lamp decision` の `effective` はゲームに返した点灯判定です。

## ビルド

Windows 上で Visual Studio の C++ x64 ツール、CMake 3.21 以上（使用する Visual Studio に対応した版）、
Git を用意します。CMake は初回の構成時に [公式 SCS Telemetry SDK 1.17](https://download.eurotrucksimulator2.com/scs_sdk_1_17.zip)
を自動取得し、SHA-256 を検証して展開します。MinHook も取得して DLL に静的リンクします。

プロジェクトのルートから以下を実行します。

```powershell
cmake -S . -B build -A x64 -DBUILD_SHARED_LIBS=OFF
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

展開済みの SDK を使う場合は、構成時に `-DSCS_SDK_ROOT="C:\path\to\scs_sdk_1_17"` を追加します。
指定先は `include\scssdk_telemetry.h` を含む SDK のルートです。既存のビルドで自動取得に切り替えるには
`-DSCS_SDK_ROOT=` を指定して再構成します。

### 対応ビルドの追加

`src\game_builds.h` の `profiles` に、ゲーム ID（ETS2 は `eut2`、ATS は `ats`）、
実行ファイルの SHA-256、PE タイムスタンプとイメージサイズ、両フックの RVA と検証用命令列、
フレアと車両の内部オフセット、およびライト種別マスクをビルド単位で登録します。
起動時にゲーム ID と SHA-256 で選択し、PE 情報と両方の命令列も一致した場合だけフックします。
これらの値は公開 SDK の ABI ではないため、追加する各ビルドで個別に調査・検証してください。
プロファイルを追加できることは、未登録の ETS2 / ATS ビルドの動作を保証するものではありません。

`build\Release` に `cornering_light_plugin.dll` と `cornering_light_plugin.ini` が生成されます。
MOD はこのビルドでは生成されません。別途作成または入手し、DLL と併せて導入します。

## ライセンス

本プロジェクトのコードは [MIT ライセンス](LICENSE) で提供します。

第三者のライセンスと著作権表示は [licenses](licenses) を参照してください。


## 対応 MOD の作り方

プラグインは車種名やアクセサリー名を判定に使わないため、他の車種でも下記の仕様を満たすコーナリングライト MOD を作ることができます。

### 左右のライトを定義する

独自に作成する MOD に `flare_vehicle` を左右 1 つずつ定義します。
プラグインが識別に使うのは **`light_type` と `state_change_duration` の組み合わせ**です。

| 側 | Hookup 名の例 | `light_type` | `state_change_duration` |
|---|---|---|---|
| 左 | `flare.cornlight.left` | `police_hooter` | `0.1273719` |
| 右 | `flare.cornlight.right` | `police_hooter` | `0.1273723` |

`police_hooter` は通常のヘッドライトやウィンカーとは別の点灯系統で通常、運転する車両には利用しないため、識別に利用しています。
`state_change_duration` はここでは左右の識別にも使うため、数値を丸めたり左右を入れ替えたりしないでください。

flare_vehicle の名称（`flare.cornlight.left` や `flare.cornlight.right`） Hookup、Part、Variant、Look 等は判定に利用しません。

次は左側の定義例です。右側は同じ `SiiNunit` ブロックの中に同じ `flare_vehicle` 定義を追加し、
名前を `flare.cornlight.right`、`state_change_duration` を `0.1273723` に変更します。

```text
SiiNunit
{
   flare_vehicle: flare.cornlight.left
   {
      # コーナリングライト判定その１：police_hooter にして、通常では点灯しないフレアに
      light_type: police_hooter
      type: spot
      setup: candela_hue_saturation
      diffuse_color: (600, 0, 0)
      specular_color: (600, 0, 0)
      range: 50
      forward_distance: false
      inner_angle: 90
      outer_angle: 150
      fade_distance: 100
      fade_span: 30
      # コーナリングライト判定その２：state_change_duration で左右のフレア判定。0.1273719 が左。0.1273723 が右。
      state_change_duration: 0.1273719
   }
}
```

### アクセサリーにロケーターを付ける

1. SCS Blender Tools でアクセサリーの SCS Root Object の下に左右の Model Locator を配置します。
   照らしたい路面に向け、それぞれ `flare_vehicle : flare.cornlight.left` と `flare_vehicle : flare.cornlight.right` を Hookup に指定します。
2. ロケーターの Part を、アクセサリーが使用する Variant に含めます。
3. モデルを書き出し、[SCS Conversion Tools](https://modding.scssoft.com/wiki/Documentation/Tools/Conversion_Tools)
   で変換します。MOD には、変換済みモデル、対象車種のアクセサリー定義、左右の Hookup を定義した SII を含めます。
   `unit` とアクセサリー定義の `def` は、MOD パッケージのルートから参照できるように配置します。

