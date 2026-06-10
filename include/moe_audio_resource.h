#pragma once
#include "audio_types.h"
#include <string>
#include <vector>
#include <map>

// 音频资源类型，对应引擎端不同的AudioBase子类
enum class MOE_AudioType {
    PCM,          // PCMAudioData
    Generated,    // GeneratedAudio  (程序生成的音频格式)
    FileStream,   // FileStreamAudio (未加密文件的流播放格式)
    MoeAudioStream,   // MoeAudioStream (加密模式下的流播放模式)
    MoeAudioStreamShare, // MoeAudioStreamShare (加密流播放，固定salt，跨文件共享密钥)
    NetworkStream // NetworkStreamAudio
};

// 音频资源注册信息，register_audio时填充，懒加载使用（后续补全）
struct AudioResourceEntry {
    AudioKey key;
    std::string file_path;
    MOE_AudioType type = MOE_AudioType::PCM;
    bool no_pack = false;
};

//资源管理模式
enum _AudioMgrMod
{
    Manual=0,   //手动控制
    Pinned,   //对应管理器的常驻资源
	Lazy      //对应管理器的普通资源（懒加载）
};
//音频资源数据结构体，包含资源管理模式和资源注册信息列表
struct _AudioResourceData
{
	_AudioMgrMod mod;              //资源管理模式
	std::vector<AudioResourceEntry> data;//资源注册信息列表

    void add(const AudioResourceEntry& entry)
    {
        data.push_back(entry);
    }
};

//输出到外部文件的资源信息结构体
struct AudioResourceOut
{
	std::string BasePath=""; //资源的路径都是基于这个路径的相对路径 ,为空时使 SDL_GetBasePath();获取

    std::map<_AudioMgrMod, _AudioResourceData> ResourceMap;
};