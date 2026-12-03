#include "xdecode.h"
#include <iostream>
#include <thread>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
}

// 棰勫勭悊鎸囦护瀵煎叆搴

///////////////////////////////////////////
/// 鍙戦佽В鐮
///////////////////////////////////////////
int XDecode::Send(const AVPacket* pkt)
{
	std::unique_lock<std::mutex> lock(mtx_);
	if (!c_) return XCODEC_ERROR;

	auto re = avcodec_send_packet(c_, pkt);
	if (re == 0) return XCODEC_OK;

	// 銆愪慨澶嶃慐AGAIN 鏄"姝ｅ父"鐨勫弽棣堬細瑙ｇ爜鍣ㄥ唴閮ㄧ紦鍐叉弧浜嗭紝
	// 闇瑕佸厛鎶婂抚鍙栬蛋锛坅vcodec_receive_frame锛夊啀鏉ラ噸鍙戣繖涓鍖咃紝
	// 缁濆逛笉鑳芥妸鍖呬涪鎺夈
	if (re == AVERROR(EAGAIN))
		return XCODEC_AGAIN;

	if (re == AVERROR_EOF)
		return XCODEC_ERROR;

	// 鍏朵綑鎵嶆槸鐪熺殑閿欒锛屾墦鍗板悗鐢变笂灞傝烦杩囪繖涓鍖
	PrintErr(re);
	return XCODEC_ERROR;
}

///////////////////////////////////////////
/// 鑾峰彇缂栫爜
///////////////////////////////////////////
bool XDecode::Recv(AVFrame* frame)
{
	std::unique_lock<std::mutex> lock(mtx_);
	if (!c_) return false;

	// 銆愪慨澶嶃戞敞鎰忥細avcodec_receive_frame 杩斿洖 AVERROR(EAGAIN) 琛ㄧず
	// "杩橀渶瑕佹洿澶氳緭鍏ュ寘"锛屾槸姝ｅ父鐘舵侊紝涓嶅簲璇ュ綋閿欒鎵撳嵃鎴栧勭悊銆
	// 杩欓噷鍙杩斿洖 bool锛岃皟鐢ㄦ柟鐢 while(Recv()) 鎶藉共鍗冲彲銆

	// 銆愯蒋瑙ｃ戯細鐩存帴瑙ｇ爜鍒扮敤鎴蜂紶杩涙潵鐨 frame 涓
	if (!c_->hw_device_ctx)
	{
		auto re = avcodec_receive_frame(c_, frame);
		if (re == 0) return true;
		return false;	// 澶辫触鐩存帴杩斿洖锛屼笉鑳藉姩鍘焒rame
	}

	// 銆愮‖瑙ｃ戯細鍒嗛厤涓涓涓存椂鐨勭‖浠 frame 鎺ユ敹鏄惧瓨鏁版嵁
	AVFrame* tmp_hw_frame = av_frame_alloc();
	if (!tmp_hw_frame) return false;

	auto re = avcodec_receive_frame(c_, tmp_hw_frame);
	if (re == 0)
	{
		// 鏄惧瓨杞鍐呭瓨锛岃浆绉诲埌鐢ㄦ埛鐨 frame 閲
		re = av_hwframe_transfer_data(frame, tmp_hw_frame, 0);
		av_frame_free(&tmp_hw_frame); // 涓存椂纭浠跺抚鐢ㄥ畬蹇呴』绔嬪埢閲婃斁
		if (re != 0)
		{
			PrintErr(re);
			return false;
		}
		return true;
	}
	// 纭瑙ｅけ璐(濡侲AGAIN)鐨勬竻鐞
	av_frame_free(&tmp_hw_frame);
	return false;
}

///////////////////////////////////////////
/// 娓呯┖瑙ｇ爜鍣ㄥ唴閮ㄧ紦鍐
///////////////////////////////////////////
void XDecode::Flush()
{
	std::unique_lock<std::mutex> lock(mtx_);
	if (!c_) return;
	// avcodec_flush_buffers 鍙涓㈠純鍐呴儴鍙傝冨抚/缂撳瓨鐨勫抚锛屼笉閲婃斁涓婁笅鏂囷紝
	// 鎵浠ヤ笉闇瑕侀噸鏂 avcodec_open2锛屽彲浠ョ洿鎺ョ户缁瑙ｇ爜
	avcodec_flush_buffers(c_);
}

///////////////////////////////////////////
/// 鑾峰彇缂撳瓨
///////////////////////////////////////////
std::vector<AVFrame*> XDecode::End()
{	
	std::vector<AVFrame*> res{};
	// 鍙栧嚭缂撳瓨褰撲腑鐨勬暟鎹
	std::unique_lock<std::mutex> lock(mtx_);
	if (!c_) return res;

	int ret = avcodec_send_packet(c_, NULL);
	if (ret < 0 && ret != AVERROR_EOF) return res;

	while (true) {
		AVFrame* out_frame = nullptr;
		// 杩欓噷濡傛灉浣跨敤纭浠跺姞閫熻佸厛鎶婄‖浠跺抚(鏄惧瓨閲)鐨
		// 璋冪敤 av_hwframe_transfer_data 杞鎹㈠悗
		// 鍐 push_back 鍒 res 鏈鍚庢妸鍘熸潵鐨勭‖浠跺抚
		// free鎺
		if (!c_->hw_device_ctx) // 杞瑙
		{
			out_frame = av_frame_alloc();
			ret = avcodec_receive_frame(c_, out_frame);
			if (ret < 0) 
			{
				av_frame_free(&out_frame);
				break;
			}
		}
		else // 纭瑙
		{
			AVFrame* hw_frame = av_frame_alloc();
			ret = avcodec_receive_frame(c_, hw_frame); 
			if (ret < 0)
			{
				av_frame_free(&hw_frame);// 澶辫触锛岄噴鏀剧‖浠跺抚
				break;
			}
			out_frame = av_frame_alloc();
			ret = av_hwframe_transfer_data(out_frame, hw_frame, 0);
			av_frame_free(&hw_frame); //  纭浠跺抚鐢ㄥ畬绔嬪埢閿姣侊紝涓嶇℃垚鍔
			if (ret != 0)
			{
				PrintErr(ret);
				av_frame_free(&out_frame); // 杞鎹㈠け璐ワ紝閲婃斁杞浠跺抚
				break;
			}
		}
		res.push_back(out_frame);
		std::cout << out_frame->format << "-" << std::flush;
	}

	return res;
}

///////////////////////////////////////////
/// 鍒濆嬪寲纭浠跺姞閫 鍒濆嬪 4 -> AV_HWDEVICE_TYPE_DXVA2
///////////////////////////////////////////
bool XDecode::initHW(int type)
{
	std::unique_lock<std::mutex> lock(mtx_);
	if (!c_) return false;

	AVBufferRef* hw_device_ctx = nullptr;	// 纭浠跺姞閫熶笂涓嬫枃
	auto re = av_hwdevice_ctx_create(&hw_device_ctx,(AVHWDeviceType)type, NULL, NULL, 0);
	if (re != 0)
	{
		PrintErr(re);
		return false;
	}
	c_->hw_device_ctx = hw_device_ctx; // 璁剧疆纭浠跺姞閫
	std::cout << "Hardware Acceleration: " << type << std::endl;
	return true;
}
