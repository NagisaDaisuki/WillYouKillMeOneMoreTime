#include "xdecodetask.h"
#include <string>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
}



XDecodeTask::~XDecodeTask()
{
	// 銆愪慨澶嶃戝繀椤诲湪杩欓噷锛堟淳鐢熺被鏋愭瀯锛夊仠绾跨▼锛
	// 鍩虹被鏋愭瀯鎵ц屾椂 decode_ / pkt_list_ / frame_ 閮藉凡缁忚閿姣佷簡
	Stop();

	// 娓呮帀闃熷垪閲屾病娑堣垂瀹岀殑鍖咃紝鍚﹀垯娉勬紡
	pkt_list_.Clear();
}

// 鍒涘缓锛堟垨閲嶅缓锛夎В鐮佸櫒銆傝皟鐢ㄨ呭繀椤绘寔鏈 mux_锛
// 淇濊瘉涓嶄細鍜屾湰绾跨▼鐨 Send/Recv 鍚屾椂鎿嶄綔鍚屼竴涓 AVCodecContext銆
bool XDecodeTask::BuildCodec(AVCodecParameters* para)
{
	if (!para)
	{
		LOGERROR("XDecodeTask::BuildCodec: para is null!");
		return false;
	}

	auto c = XDecode::Create(para->codec_id, false);
	if (!c)
	{
		LOGERROR("XDecode::Create failed!");
		return false;
	}

	// 澶嶅埗瑙嗛戝弬鏁
	if (avcodec_parameters_to_context(c, para) < 0)
	{
		LOGERROR("avcodec_parameters_to_context failed!");
		avcodec_free_context(&c);
		return false;
	}

	decode_.set_c(c);	// set_c 鍐呴儴浼氶噴鏀句笂涓涓涓婁笅鏂囷紝鎵浠ラ噸杩炲悗閲嶅缓鏄瀹夊叏鐨
	if (!decode_.Open())
	{
		LOGERROR("decode_.Open() failed!");
		return false;
	}

	LOGINFO("Open codec success!");
	return true;
}

bool XDecodeTask::Open(AVCodecParameters* para, int stream_index)
{
	if (!para)
	{
		LOGERROR("para is null!");
		return false; // 蹇呴』浼犻掕嗛戝弬鏁
	}

	std::unique_lock<std::mutex> lock(mux_);
	stream_index_ = stream_index;
	return BuildCodec(para);
}

// 璐ｄ换閾惧勭悊鍑芥暟
// 銆愭敞鎰忋戣繖涓鍑芥暟杩愯屽湪"瑙ｅ皝瑁呯嚎绋"閲岋紝鍙鍋氬叆闃燂紝缁濅笉鑳介樆濉
void XDecodeTask::Do(AVPacket* pkt) 
{
	if (!pkt) return;

	// 銆愪慨澶嶃戜笉鍐嶇‖缂栫爜 0锛
	// 鍘熸潵鍐 pkt->stream_index != 0锛屽彧瑕佹祦鐨勯『搴忎笉鏄"瑙嗛戝湪绗 0 璺"锛
	// 鎴栬呴噸杩炲悗娴佺殑绱㈠紩鍙樹簡锛屾墍鏈夎嗛戝寘閮戒細琚鎮勬倓涓㈡帀
	if (pkt->stream_index != stream_index_)
	{
		return;
	}

	pkt_list_.Push(pkt);
}

// 璐ｄ换閾"閲嶇疆"浜嬩欢锛氭柇娴 / 閲嶈繛 / 鍙傛暟鍙樻洿涔嬪悗鐢变笂娓稿箍鎾涓嬫潵
void XDecodeTask::OnReset()
{
	// 銆愪慨澶嶃戞竻鎺夋柇娴佸墠娈嬬暀鐨勫寘銆傚畠浠灞炰簬涓婁竴娈垫祦锛宲ts 宸茬粡鏂灞傦紝
	// 缁х画鍠傜粰瑙ｇ爜鍣ㄥ彧浼氳姳灞忥紝鑰屼笖瑕佸緢涔呮墠鑳借拷涓婃柊娴
	pkt_list_.Clear();

	std::unique_lock<std::mutex> lock(mux_);
	// 銆愪慨澶嶃戣锋眰 flush锛氱湡姝ｇ殑 avcodec_flush_buffers 浜ょ粰瑙ｇ爜绾跨▼鎵ц岋紝
	// 杩欐牱涓嶄細鍜屽畠鐨 Send/Recv 鎶㈣В鐮佸櫒涓婁笅鏂
	need_flush_ = true;

	LOGINFO("XDecodeTask::OnReset: 宸叉竻绌洪槦鍒楋紝绛夊緟瑙ｇ爜绾跨▼ flush");
}

// 璐ｄ换閾"鍙傛暟鍙樻洿"浜嬩欢
void XDecodeTask::OnParamChanged(XPara* para)
{
	if (!para || !para->para) return;

	pkt_list_.Clear();

	std::unique_lock<std::mutex> lock(mux_);

	// 娣辨嫹璐濅竴浠藉弬鏁帮細para 鏄涓婃父鐨勪复鏃跺硅薄锛岃繑鍥炲悗灏变笉淇濊瘉鏈夋晥浜
	if (!pending_para_)
		pending_para_.reset(XPara::Create());
	avcodec_parameters_copy(pending_para_->para, para->para);
	if (para->time_base && pending_para_->time_base)
		*pending_para_->time_base = *para->time_base;

	// 銆愪慨澶嶃戦噸杩炲悗濡傛灉鍒嗚鲸鐜/缂栫爜妗ｄ綅鍙樹簡锛屾棫鐨 AVCodecContext 鏄瑙ｄ笉浜嗘柊娴佺殑锛
	// 蹇呴』閲嶅缓銆傜疆鏍囧織锛岀敱瑙ｇ爜绾跨▼鑷宸遍噸寤恒
	need_reopen_ = true;

	LOGINFO("XDecodeTask::OnParamChanged: 鏀跺埌鏂板弬鏁帮紝绛夊緟閲嶅缓瑙ｇ爜鍣");
}

void XDecodeTask::ApplyPending()
{
	std::unique_lock<std::mutex> lock(mux_);

	if (need_reopen_)
	{
		need_reopen_ = false;
		need_flush_ = false;	// 閲嶅缓鏈韬灏辩瓑浠蜂簬娓呯┖缂撳啿

		if (pending_para_)
		{
			LOGINFO("XDecodeTask: 瑙嗛戝弬鏁板彉鏇达紝閲嶅缓瑙ｇ爜鍣");
			if (!BuildCodec(pending_para_->para))
				LOGERROR("XDecodeTask: 閲嶅缓瑙ｇ爜鍣ㄥけ璐");
			pending_para_.reset();
		}
		return;
	}

	if (need_flush_)
	{
		need_flush_ = false;
		// 銆愪慨澶嶃戝叧閿锛氫笉娓 avcodec 鍐呴儴缂撳啿锛岄噸杩炲悗瀹冧細缁х画鍚愭棫甯с
		// 鎴栬呭洜涓哄弬鑰冨抚缂哄け鐤鐙傛姤閿
		decode_.Flush();
	}
}

int XDecodeTask::DrainFrames()
{
	int n = 0;
	while (!is_exit_)
	{
		std::unique_lock<std::mutex> lock(mux_);
		if (!frame_) break;
		if (!decode_.Recv(frame_)) break;	// 娌℃湁鏇村氬抚浜嗭紙鍚 EAGAIN锛

		++n;
		// TODO: 瑙ｇ爜鍚庣殑 frame 搴旇ョ户缁娌胯矗浠婚摼寰涓嬭蛋锛堥佹樉 / 缂栫爜 / 鎺ㄦ祦锛夛紝
		//       杩欓噷鍏堝彧缁熻℃暟閲
		std::cout << "@" << std::flush;
	}
	return n;
}

// 绾跨▼涓诲嚱鏁
void XDecodeTask::Main() 
{
	{
		std::unique_lock<std::mutex> lock(mux_);
		if (!frame_) // frame娌℃湁琚鐢宠
		{
			frame_ = av_frame_alloc();
		}
		if (!frame_)
		{
			LOGFATAL("XDecodeTask: av_frame_alloc failed");
			return;
		}
	}

	while (!is_exit_) 
	{
		// 鍏堝勭悊涓婃父鎶曢掕繃鏉ョ殑"閲嶅缓 / flush"璇锋眰
		ApplyPending();

		// 銆愪慨澶嶃戞潯浠跺彉閲忕瓑寰咃紝鏈澶氶樆濉 20ms锛
		// 鍘熷疄鐜版槸 Pop 绔嬪嵆杩斿洖 nullptr + 鑷宸 sleep(1ms) 杞璇
		AVPacket* pkt = pkt_list_.Pop(20);
		if (!pkt) 
		{
			continue;
		}

		// 銆愪慨澶嶃慐AGAIN 涓嶈兘涓㈠寘锛
		// 瑙ｇ爜鍣ㄥ唴閮ㄧ紦鍐叉弧鏃 Send 杩斿洖 EAGAIN锛屾ｇ‘鍋氭硶鏄鍏堟妸甯у彇璧拌吘鍑虹┖闂达紝
		// 鍐嶉噸鍙戝悓涓鍖呫傚師鏉ョ洿鎺 av_packet_free 鎺夛紝绛変簬闅忔満涓㈠抚銆
		for (int i = 0; i < 16 && !is_exit_; ++i)
		{
			int re = decode_.Send(pkt);
			if (re == XCODEC_AGAIN)
			{
				if (DrainFrames() == 0)
					break;	// 涓甯ч兘鍙栦笉鍑烘潵锛岃存槑鐪熺殑鍗′綇浜嗭紝鏀惧純杩欎竴鍖呴伩鍏嶆诲惊鐜
				continue;	// 鑵惧嚭绌洪棿鍚庨噸鍙
			}
			break;
		}

		av_packet_free(&pkt); // 鍚庨潰浣跨敤鏅鸿兘鎸囬拡鑷鍔ㄩ噴鏀

		// 銆愪慨澶嶃戞瘡涓鍖呬箣鍚庨兘鎶婂唴閮ㄧ紦鍐叉娊骞层
		// 鍘熷疄鐜颁竴涓鍖呭彧 Recv 涓娆★細涓涓鍖呰В鍑哄氬抚鏃讹紝澶氬嚭鏉ョ殑甯т細绉鍘嬪湪
		// 瑙ｇ爜鍣ㄥ唴閮锛岃〃鐜颁负鐢婚潰寤惰繜瓒婃潵瓒婂ぇ锛屾渶鍚 Send 涓鐩 EAGAIN銆
		DrainFrames();
	}

	{
		std::unique_lock<std::mutex> lock(mux_);
		if (frame_)
			av_frame_free(&frame_); // 绾跨▼缁撴潫鏃堕噴鏀 frame
	}
}
