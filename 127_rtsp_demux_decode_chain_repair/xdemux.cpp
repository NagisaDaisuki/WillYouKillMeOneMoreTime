#include "xdemux.h"
#include "xtools.h"
#include <iostream>
#include <thread>
#include <sstream>
#include <string>
extern "C" {
#include <libavformat/avformat.h>
}

// 棰勫勭悊鍛戒护瀵煎叆搴

AVFormatContext* XDemux::Open(const char* url, int connect_timeout_ms)
{
	if (!url) return nullptr;
	if (connect_timeout_ms <= 0) connect_timeout_ms = 5000;

	// 杩炴帴闃舵电敤"杩炴帴瓒呮椂"锛屾墦寮鎴愬姛涔嬪悗鐢变笂灞傚啀鍒囧洖"璇昏秴鏃"
	time_out_ms_ = connect_timeout_ms;
	ResetTimeout();

	// 銆愪慨澶1銆戝厛鍒嗛厤涓婁笅鏂囷紝鎵嶈兘璧跺湪 avformat_open_input 涔嬪墠鎶婅秴鏃跺洖璋冭呬笂銆
	// 鍘熷疄鐜版槸 avformat_open_input(&c, url, ...) 涔嬪悗鎵嶅湪 set_c 閲岃呭洖璋冿紝
	// 浜庢槸"杩炴帴 + find_stream_info"杩欎竴娈靛畬鍏ㄦ槸瑁哥殑锛
	// 杩炰竴涓涓嶉氱殑 RTSP 鍦板潃浼氫竴鐩撮樆濉炲埌绯荤粺 TCP 瓒呮椂锛堝嚑鍗佺掞級锛
	// 鑰屼笖杩欐垫椂闂撮噷 Stop() 涔熸墦涓嶆柇绾跨▼銆
	AVFormatContext* c = avformat_alloc_context();
	if (!c)
	{
		LOGERROR("XDemux::Open: avformat_alloc_context failed");
		return nullptr;
	}
	ApplyInterrupt(c);

	AVDictionary* opts = nullptr;
	av_dict_set(&opts, "rtsp_transport", "tcp", 0); // 浼犺緭濯掍綋娴佷负 tcp鍗忚锛岄粯璁 udp

	// 銆愪慨澶2銆戣秴鏃堕夐」銆
	//  - stimeout 浠 FFmpeg 5.0 璧锋爣璁板簾寮冿紝6.x 宸茬粡绉婚櫎锛"Option not found"锛
	//  - 鏂扮増鏈缁熶竴鐢 rw_timeout锛堝崟浣嶅井绉掞級
	// 涓や釜閿閮借撅細鑰佺増鏈璁 stimeout锛屾柊鐗堟湰璁 rw_timeout锛屽氬嚭鏉ョ殑閿涓嶄細鎶ラ敊锛
	// 鍙浼氫互"鏈鍖归厤閫夐」"鐨勫舰寮忕暀鍦ㄥ瓧鍏搁噷銆
	std::string us = std::to_string((long long)connect_timeout_ms * 1000);
	av_dict_set(&opts, "stimeout", us.c_str(), 0);
	av_dict_set(&opts, "rw_timeout", us.c_str(), 0);

	// 鎵撳紑灏佽呬笂涓嬫枃
	int re = avformat_open_input(&c, url, NULL, &opts);
	if (opts)
		av_dict_free(&opts);
	if (re != 0)
	{
		std::stringstream ss;
		ss << "XDemux::Open: avformat_open_input failed: " << url;
		LOGERROR(ss.str());
		PrintErr(re);
		// 澶辫触鏃 FFmpeg 宸茬粡鎶 c 閲婃斁骞舵妸鎸囬拡缃绌猴紝杩欓噷涓嶉渶瑕佷篃涓嶅簲璇ュ啀 close
		return nullptr;
	}

	// 鑾峰彇濯掍綋淇℃伅锛堝悓鏍峰彈涓婇潰瑁呯殑涓鏂鍥炶皟淇濇姢锛
	re = avformat_find_stream_info(c, NULL);
	if (re < 0)
	{
		LOGERROR("XDemux::Open: avformat_find_stream_info failed");
		PrintErr(re);
		avformat_close_input(&c);
		return nullptr;
	}

	// 鎵撳嵃杈撳叆灏佽呬俊鎭
	av_dump_format(c, 0, url, 0); // 璁惧畾杈撳嚭涓婁笅鏂 0
	return c;
}

int XDemux::Read(AVPacket* pkt)
{
	if (!pkt) return XREAD_ERROR;

	std::unique_lock<std::mutex> lock(mux_);
	if (!c_)
		return XREAD_ERROR;

	auto re = av_read_frame(c_, pkt);

	// 銆愪慨澶3銆戜笁鎬佽繑鍥烇細
	// EAGAIN 璇存槑鍙鏄鏆傛椂娌℃湁鏁版嵁锛堝唴閮ㄧ紦鍐茬┖/杩樻病鍒颁笅涓甯э級锛岃繛鎺ユ槸濂界殑锛
	// 涓婂眰搴旇ョ瓑涓浼氬効鍐嶈伙紝缁濅笉鑳藉綋鏂绾垮幓閲嶈繛銆
	if (re == AVERROR(EAGAIN))
		return XREAD_AGAIN;

	if (re < 0)
	{
		last_error_ = re;

		// 銆愪慨澶4銆戞渶鍏抽敭鐨勪竴澶勶細浠讳綍璇婚敊璇閮界洿鎺ユ爣璁颁负"鏈杩炴帴"銆
		// 鍘熷疄鐜伴噷 is_connected_ 鍙鏈夊湪 IsTimeout() 閲屾墠浼氳缃 false锛
		// 鑰 TCP 琚 RST銆佸圭鍙 TEARDOWN 鏃 av_read_frame 鏄"绔嬪埢杩斿洖閿欒"鐨勶紝
		// 涓鏂鍥炶皟鏍规湰涓嶄細琚璋冪敤 鈥斺 浜庢槸 is_connected_ 涓鐩存槸 true锛
		// 涓婂眰鍒ゆ柇 !is_connected() 姘歌繙涓嶆垚绔嬶紝姘歌繙涓嶄細閲嶈繛锛
		// 鍙浼氫互 1ms 鐨勮妭濂忔棤闄愭墦鍗 "-"銆
		is_connected_ = false;

		// AVERROR_EXIT 鏄鎴戜滑鑷宸辩殑瓒呮椂鍥炶皟涓诲姩涓鏂鐨勶紝涓嶅繀鍒峰睆
		if (re != AVERROR_EXIT)
			PrintErr(re);
		return XREAD_ERROR;
	}

	// 姣忔¤讳竴甯ц℃椂
	last_time_ms_ = NowMs();
	return XREAD_OK;
}

bool XDemux::Seek(long long pts, int stream_index)
{
	std::unique_lock<std::mutex> lock(mux_);
	if (!c_)
		return false;
	auto re = av_seek_frame(c_, stream_index, pts, AVSEEK_FLAG_FRAME | AVSEEK_FLAG_BACKWARD);
	BERR(re);
	return true;
}
