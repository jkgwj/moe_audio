#pragma once
#include <string>

// 资源加载目标PCM格式
enum class MOE_AudioFormat {
    F32,  // SDL_AUDIO_F32 默认
    S16,  // SDL_AUDIO_S16
    S32,  // SDL_AUDIO_S32
};

// 解码输出信息
struct AudioDecodeInfo {
    int sample_rate = 0;
    int channels = 0;
};

// miniaudio 音频解码工具类，纯静态方法，不可实例化
class MOE_Decoder {
public:
    // 从内存数据解码，默认输出F32
    // data: 编码音频数据指针  data_size: 数据大小(字节)
    // out_size: 输出PCM数据大小(字节)  out_info: 输出音频信息
    // 返回malloc分配的PCM数据指针，调用者负责free
    static unsigned char* decode(const unsigned char* data, int data_size,
                                  int& out_size, AudioDecodeInfo& out_info);

    // 从内存数据解码，指定目标格式
    static unsigned char* decode_ex(const unsigned char* data, int data_size,
                                     int& out_size, AudioDecodeInfo& out_info,
                                     MOE_AudioFormat target_format);

    // 从文件直接解码（无加密裸音频文件），默认输出F32
    static unsigned char* decode_from_file(const std::string& file_path,
                                            int& out_size, AudioDecodeInfo& out_info);

    // 从文件直接解码，指定目标格式
    static unsigned char* decode_from_file_ex(const std::string& file_path,
                                               int& out_size, AudioDecodeInfo& out_info,
                                               MOE_AudioFormat target_format);

private:
    MOE_Decoder() = delete;
    ~MOE_Decoder() = delete;
    MOE_Decoder(const MOE_Decoder&) = delete;
    MOE_Decoder& operator=(const MOE_Decoder&) = delete;

    // 将MOE_AudioFormat转换为miniaudio的ma_format
    static int _to_ma_format(MOE_AudioFormat format);
};
