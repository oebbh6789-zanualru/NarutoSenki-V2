#pragma once
#include "LoadLayer.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

class SelectLayer : public Layer
{
public:
	~SelectLayer();

	const char *_selectHero = nullptr;
	const char *_playerSelect = nullptr;
	const char *_com1Select = nullptr;
	const char *_com2Select = nullptr;
	const char *_com3Select = nullptr;
	CCArray *_selectList = nullptr;

	void setSelectHero(const char *var) { _playerSelect = var; }
	// Pilihan musuh: dari Lua panggil setCom1Select("enemy:NamaKarakter"),
	// jadi binding tolua (.pkg) tidak perlu diubah
	std::vector<std::string> _enemySelects;
	void setCom1Select(const char *var)
	{
		if (var && std::strncmp(var, "enemy:", 6) == 0)
			_enemySelects.push_back(var + 6);
		else
			_com1Select = var;
	}
	void setCom2Select(const char *var) { _com2Select = var; }
	void setCom3Select(const char *var) { _com3Select = var; }
	void setSelectList(CCArray *var) { _selectList = var; }

	void onGameStart();
	void setPlayerSelected(const char *charName) {}

	CREATE_FUNC(SelectLayer);

private:
	void onExitTransitionDidStart();
	void onEnterTransitionDidFinish();
	void keyBackClicked();

	bool isStart = false;
};
