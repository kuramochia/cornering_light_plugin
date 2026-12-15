#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>

namespace game_builds {

using Digest = std::array<unsigned char, 32>;

struct Hook {
    // RVA はロード先イメージの先頭からの相対アドレス。ファイル内オフセットではない。
    std::size_t rva;
    // フックを作成する前に照合する、対象関数の先頭命令列。
    std::span<const unsigned char> bytes;
};

struct Profile {
    // SDK が通知するゲーム ID と、ディスク上の EXE 全体の SHA-256 でビルドを特定する。
    std::string_view game_id;
    std::string_view name;
    Digest sha256;
    // PE ヘッダーの TimeDateStamp と SizeOfImage。ファイルの更新日時やサイズではない。
    std::uint32_t timestamp;
    std::uint32_t image_size;
    Hook lamp_state;
    // SDK の truck.light.lblinker に対応する点滅位相 getter。
    Hook phase_getter;
    // 以下は公開 SDK の ABI ではなく、対応ビルドの内部構造におけるバイトオフセット。
    // フレアから種別マスク、state_change_duration のビット列、ライトフラグへのポインターを読む。
    std::size_t flare_type_offset;
    std::size_t flare_marker_offset;
    std::size_t flare_light_flags_offset;
    // getter の this から車両ポインターを取得し、ライトフラグのアドレスで自車を照合する。
    std::size_t telemetry_vehicle_offset;
    std::size_t vehicle_light_flags_offset;
    // MOD が識別に使う police_hooter に対応するビルド固有のマスク。
    std::uint32_t flare_type_mask;
};

inline constexpr std::array<unsigned char, 19> ets2_162_lamp_bytes{
    0x8b, 0x91, 0x30, 0x02, 0x00, 0x00, 0x48, 0x8b, 0x81, 0x38,
    0x02, 0x00, 0x00, 0x81, 0xfa, 0x00, 0x00, 0x01, 0x00,
};
inline constexpr std::array<unsigned char, 24> ets2_162_phase_bytes{
    0x48, 0x8b, 0x41, 0x18, 0x48, 0x85, 0xc0, 0x74, 0x0c, 0xf6, 0x80, 0xa0,
    0x02, 0x00, 0x00, 0x40, 0x74, 0x03, 0xb0, 0x01, 0xc3, 0x32, 0xc0, 0xc3,
};

// 新しい ETS2 / ATS ビルドは、対象 EXE で各値を確認したうえで別の項目として追加する。
// ゲーム ID やバージョン表記だけでは既存プロファイルを流用しない。
inline constexpr std::array profiles{
    Profile{
        "eut2", "ETS2 1.62.3.3",
        {0x05, 0x5e, 0xc5, 0x34, 0x3d, 0x53, 0xbd, 0x42,
         0x7d, 0xe5, 0x4b, 0x06, 0xec, 0xa7, 0x49, 0x37,
         0xf0, 0xd3, 0x48, 0xdb, 0xb0, 0xc5, 0xd7, 0x18,
         0x62, 0xed, 0xdd, 0xcf, 0x45, 0xe2, 0xdb, 0x66},
        0x6af6fd2f, 0x39f8000,
        {0x8e34e0, ets2_162_lamp_bytes}, {0x5e7ca0, ets2_162_phase_bytes},
        0x230, 0x104, 0x238, // フレア: 種別、識別値、ライトフラグ参照
        0x18, 0x2a0,        // getter から車両、車両からライトフラグ
        0x2000,             // police_hooter
    },
    Profile{
        "eut2", "ETS2 1.62.4.2",
        {0xa9, 0x4f, 0x93, 0x0a, 0x43, 0x21, 0xec, 0x4f,
         0x1e, 0x98, 0x4e, 0x45, 0x50, 0xb7, 0x26, 0x67,
         0xaf, 0x50, 0xe8, 0xae, 0x0a, 0x0c, 0xb9, 0x05,
         0x7c, 0x22, 0xdf, 0xa6, 0x97, 0x55, 0xc4, 0x85},
        0x6b1fc7b1, 0x39f9000,
        {0x8e3ca0, ets2_162_lamp_bytes}, {0x5e7fe0, ets2_162_phase_bytes},
        0x230, 0x104, 0x238, // フレア: 種別、識別値、ライトフラグ参照
        0x18, 0x2a0,        // getter から車両、車両からライトフラグ
        0x2000,             // police_hooter
    },
};

inline const Profile* find(std::span<const Profile> candidates, std::string_view game_id, const Digest& digest)
{
    for (const auto& profile : candidates) {
        if (profile.game_id == game_id && profile.sha256 == digest) {
            return &profile;
        }
    }
    return nullptr;
}

inline bool matches_image(const Profile& profile, std::uint32_t timestamp, std::uint32_t image_size,
    std::span<const unsigned char> image)
{
    // ハッシュで選んだプロファイルをロード済みイメージと照合し、両方のフックを検証する。
    if (profile.timestamp != timestamp || profile.image_size != image_size || image.size() != image_size) {
        return false;
    }
    const auto matches_hook = [image](const Hook& hook) {
        return !hook.bytes.empty() && hook.rva <= image.size() && hook.bytes.size() <= image.size() - hook.rva
            && std::memcmp(image.data() + hook.rva, hook.bytes.data(), hook.bytes.size()) == 0;
    };
    return matches_hook(profile.lamp_state) && matches_hook(profile.phase_getter);
}

} // namespace game_builds
