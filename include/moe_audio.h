#pragma once
#include "audio_api.h"

class MoeAudio
{
public:
	  static AudioEngine* Init(std::string data_path,std::string unpack_key="") {
		  mgr = AudioDataManager::Instance();
		  mgr->set_unpack_key(unpack_key);
		  mgr->load_audio_manifest(data_path);
		  timer = mgr->get_timer();

		  eng = AudioEngine::Instance();
		  eng->set_data_manager(mgr);
		  mgr->set_engine(eng);
	  }
	  static Timer* GetTimer() { return timer; }
	  static void Free() {
		  eng->Free();
		  mgr->Free();
	  }
private:
	  MoeAudio();
	~MoeAudio();
	static AudioEngine* eng;
	static AudioDataManager* mgr;
	static Timer* timer;
};

MoeAudio::MoeAudio()
{
}

MoeAudio::~MoeAudio()
{
}