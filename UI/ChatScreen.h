#pragma once

#include "ppsspp_config.h"
#include "Common/UI/UIScreen.h"

class ChatMenu : public UI::AnchorLayout {
public:
	ChatMenu(int token, const Bounds &screenBounds, ScreenManager *screenManager, UI::LayoutParams *lp = nullptr)
		: UI::AnchorLayout(lp), screenManager_(screenManager), token_(token) {
		CreateSubviews(screenBounds);
	}
	void Update() override;
	bool SubviewFocused(UI::View *view) override;

	void Close();
	static int MessageCount();

	bool Contains(float x, float y) const {
		if (box_)
			return box_->GetBounds().Contains(x, y);
		return false;
	}

private:
	void CreateSubviews(const Bounds &screenBounds);
	void CreateContents(UI::ViewGroup *parent);
	void UpdateChat();

	void OnAskForChatMessage(UI::EventParams &e);

	void OnSubmitMessage(UI::EventParams &e);

	UI::TextEdit *chatEdit_ = nullptr;
	UI::ScrollView *scroll_ = nullptr;
	UI::LinearLayout *chatVert_ = nullptr;
	UI::LinearLayout *box_ = nullptr;
	ScreenManager *screenManager_;

	UI::LinearLayout *channels_ = nullptr;
	UI::Button *globalButton_ = nullptr;
	UI::Button *roomButton_ = nullptr;
	int Destination() const { return room_ ? (roomToken_ ? roomToken_ : -1) : 0; }
	int roomToken_ = 0;
	int draftDestination_ = 0;
	bool drafting_ = false;
	bool room_ = false;
	bool infra_ = false;
	int chatChangeID_ = 0;
	bool toBottom_ = true;
	bool promptInput_ = false;
	int token_;
	std::string messageTemp_;
	UI::Clickable *chatButton_ = nullptr;
};
