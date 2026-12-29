#include "LoadLayer.h"
#include "GameMode/GameModeImpl.h"
#include "Utils/CrashReporter.hpp"
#if CC_TARGET_PLATFORM == CC_PLATFORM_ANDROID
#include <dirent.h>
#endif

#if CC_TARGET_PLATFORM == CC_PLATFORM_ANDROID
namespace cocos2d
{
// didefinisikan di CCFileUtilsAndroid.cpp
void ccAndroidListAssets(const std::string &prefix, std::vector<std::string> &out);
}
#endif

// Cek file lewat semua search path, termasuk folder luar (kartu SD)
static bool fileAda(const string &p)
{
	auto fu = FileUtils::sharedFileUtils();
	return fu->isFileExist(fu->fullPathForFilename(p.c_str()));
}

// ===== Skin karakter =====
// Skin = folder aset terpisah: Unit/Ninja/<Nama>_skin/<namaSkin>/<Nama>.plist (+ tekstur)
// Nama frame di plist skin harus sama dengan aslinya. File yang tidak ada di folder skin
// diambil dari folder default (Unit/Ninja/<Nama>/).
// Pilihan skin disimpan Lua lewat save.string('skin_<Nama>', '<namaSkin>'); "" = default
string getCharSkin(const string &name)
{
	return UserDefault::sharedUserDefault()->getStringForKey(("skin_" + name).c_str(), "");
}

// Folder karakter yang dipakai (skin kalau aktif dan plist utamanya ada, kalau tidak default)
static string getCharDir(const string &name)
{
	auto skin = getCharSkin(name);
	if (!skin.empty())
	{
		auto dir = format("Unit/Ninja/{}_skin/{}/", name, skin);
		if (fileAda(format("{}{}.plist", dir, name)))
			return dir;
	}
	return format("Unit/Ninja/{}/", name);
}

// File milik karakter: coba folder skin dulu, lalu folder default
static string findCharFile(const string &name, const string &file)
{
	auto p = getCharDir(name) + file;
	if (fileAda(p))
		return p;
	return format("Unit/Ninja/{}/{}", name, file);
}

// Daftar skin yang ditemukan (nama subfolder), default tidak termasuk
vector<string> getCharSkins(const string &name)
{
	vector<string> result;
	auto dir = format("Unit/Ninja/{}_skin/", name);
	auto add = [&](const string &s)
	{
		if (!s.empty() && std::find(result.begin(), result.end(), s) == result.end())
			result.push_back(s);
	};
#if CC_TARGET_PLATFORM == CC_PLATFORM_ANDROID
	vector<string> files;
	cocos2d::ccAndroidListAssets("assets/" + dir, files);
	for (const auto &f : files)
	{
		if (f.size() <= 7 + dir.size())
			continue;
		string rest = f.substr(7 + dir.size()); // buang "assets/" dan folder skin
		add(rest.substr(0, rest.find('/')));
	}
	for (const auto &root : FileUtils::sharedFileUtils()->getSearchPaths())
	{
		if (root.empty() || root[0] != '/')
			continue;
		DIR *d = opendir((string(root) + dir).c_str());
		if (d == nullptr)
			continue;
		while (dirent *e = readdir(d))
		{
			string n = e->d_name;
			if (n != "." && n != ".." && e->d_type == DT_DIR)
				add(n);
		}
		closedir(d);
	}
	std::sort(result.begin(), result.end());
#endif
	return result;
}

// Pembungkus addSprites/removeSprites yang mencatat jejak untuk laporan crash
static void loadPlist(const string &p)
{
	if (!fileAda(p.c_str()))
	{
		// Peringatan saja, game tidak ditutup
		CrashReporter::warn("Plist tidak ditemukan:\n" + p);
		return;
	}
	CrashReporter::breadcrumb(("memuat plist " + p).c_str());
	addSprites(p);
}

static void unloadPlist(const string &p)
{
	CrashReporter::breadcrumb(("melepas plist " + p).c_str());
	// Unit tertentu (mis. Parents milik Chiyo) tidak punya plist di path standar.
	// Melepas plist yang tidak ada membuat engine mengakses data kosong dan crash.
	if (!fileAda(p.c_str()))
		return;
	removeSprites(p);
		// Lepas tekstur pasangan plist ini dari cache (hanya milik plist ini)
//	if (p.size() > 6 && p.compare(p.size() - 6, 6, ".plist") == 0)
	{
		string base = p.substr(0, p.size() - 6);
		CCTextureCache *tc = CCTextureCache::sharedTextureCache();
		tc->removeTextureForKey((base + ".pvr.ccz").c_str());
		tc->removeTextureForKey((base + ".astc").c_str());
		tc->removeTextureForKey((base + ".png").c_str());
	}
}

// Dipanggil oleh engine (CCTexture2D dan CCTexturePVR) saat memuat tekstur gagal
void ccReportError(const char *message)
{
	CrashReporter::warn(message);
}

LoadLayer::LoadLayer()
{
	loadNum = 0;
	_hudLayer = nullptr;
	_bgLayer = nullptr;
	_hudLayer = nullptr;
	_isHardCoreMode = true;
	_enableGear = true;
}

bool LoadLayer::init()
{
	if (!Layer::init())
		return false;

	// produce the menu_bar
	Sprite *menu_bar_b = Sprite::create("menu_bar2.png");
	menu_bar_b->setAnchorPoint(Vec2(0, 0));
	FULL_SCREEN_SPRITE(menu_bar_b);
	addChild(menu_bar_b, 2);

	Sprite *menu_bar_t = Sprite::create("menu_bar3.png");
	menu_bar_t->setAnchorPoint(Vec2(0, 0));
	menu_bar_t->setPosition(Vec2(0, winSize.height - menu_bar_t->getContentSize().height));
	FULL_SCREEN_SPRITE(menu_bar_t);
	addChild(menu_bar_t, 2);

	Sprite *loading_title = Sprite::createWithSpriteFrameName("loading_title.png");
	loading_title->setAnchorPoint(Vec2(0, 0));
	loading_title->setPosition(Vec2(2, winSize.height - loading_title->getContentSize().height - 2));
	addChild(loading_title, 3);

	// produce the cloud
	Sprite *cloud_left = Sprite::createWithSpriteFrameName("cloud.png");
	cloud_left->setPosition(Vec2(0, 15));
	cloud_left->setFlipX(true);
	cloud_left->setFlipY(true);
	cloud_left->setAnchorPoint(Vec2(0, 0));
	addChild(cloud_left, 1);

	auto cmv1 = MoveBy::create(1, Vec2(-15, 0));
	auto cseq1 = RepeatForever::create(newSequence(cmv1, cmv1->reverse()));
	cloud_left->runAction(cseq1);

	Sprite *cloud_right = Sprite::createWithSpriteFrameName("cloud.png");
	cloud_right->setPosition(Vec2(winSize.width - cloud_right->getContentSize().width,
								  winSize.height - (cloud_right->getContentSize().height + 15)));
	cloud_right->setAnchorPoint(Vec2(0, 0));
	addChild(cloud_right, 1);

	auto cmv2 = MoveBy::create(1, Vec2(15, 0));
	auto cseq2 = RepeatForever::create(newSequence(cmv2, cmv2->reverse()));
	cloud_right->runAction(cseq2);

	const auto &gd = getGameModeHandler()->getGameData();
	_enableGear = gd.enableGear;
	_isHardCoreMode = gd.isHardCore;

	return true;
}

// Daftar plist tambahan milik karakter (selain Nama.plist dan Nama_Skill.plist).
// Android: semua .plist di folder karakter dibaca otomatis (urut abjad), nama bebas.
// Platform lain: pola Nama_2.plist, Nama_3.plist, ... dan Nama_Skill_2.plist, ...
static vector<string> getExtraPlists(const string &name)
{
	vector<string> result;
	auto dir = getCharDir(name);
	auto mainPlist = format("{}{}.plist", dir, name);
	auto skillPlist = format("{}{}_Skill.plist", dir, name);

#if CC_TARGET_PLATFORM == CC_PLATFORM_ANDROID
	vector<string> files;
	cocos2d::ccAndroidListAssets("assets/" + dir, files);
	for (const auto &f : files)
	{
		string path = f.substr(7); // buang "assets/"
		if (path.size() <= dir.size() + 6)
			continue;
		string rest = path.substr(dir.size());
		if (rest.find('/') != string::npos) // abaikan subfolder
			continue;
		if (rest.compare(rest.size() - 6, 6, ".plist") != 0)
			continue;
		if (path == mainPlist || path == skillPlist)
			continue;
		result.push_back(path);
	}
	// Cari juga di folder luar (search path berjalur penuh, aktif kalau ada aktif.txt)
	for (const auto &root : FileUtils::sharedFileUtils()->getSearchPaths())
	{
		if (root.empty() || root[0] != '/')
			continue;
		DIR *d = opendir((string(root) + dir.c_str()).c_str());
		if (d == nullptr)
			continue;
		while (dirent *e = readdir(d))
		{
			string file = e->d_name;
			if (file.size() <= 6 || file.compare(file.size() - 6, 6, ".plist") != 0)
				continue;
			string path = string(dir.c_str()) + file;
			if (path == mainPlist.c_str() || path == skillPlist.c_str())
				continue;
			if (std::find(result.begin(), result.end(), path) == result.end())
				result.push_back(path);
		}
		closedir(d);
	}
	std::sort(result.begin(), result.end());
#else
	for (int n = 2;; ++n)
	{
		auto extra = format("{}{}_{}.plist", dir, name, n);
		if (!fileAda(extra.c_str()))
			break;
		result.push_back(extra);
	}
	for (int n = 2;; ++n)
	{
		auto extra = format("{}{}_Skill_{}.plist", dir, name, n);
		if (!fileAda(extra.c_str()))
			break;
		result.push_back(extra);
	}
#endif
	return result;
}

void LoadLayer::preloadIMG()
{
	auto herosDataVector = getGameModeHandler()->getHerosArray();
	int count = herosDataVector.size();
	if (count == 2) // 1v1
		count = 0;
	else if (count == 4) // Boss mode (3v1)
		count = 3;
	else if (count == 5) // Boss mode (4v1)
		count = 4;
	else if (count == 6) // 3v3
		count = 3;
	else if (count == 8) // 4v4
		count = 4;

	int i = 0;
	for (const auto &data : herosDataVector)
	{
		auto name = data.name;
		if (std::find(loadVector.begin(), loadVector.end(), name) == loadVector.end())
		{
			perloadCharIMG(name.c_str());
			loadVector.push_back(name);
		}

		if (i == 0 || (i < count && _enableGear))
			setLoadingAnimation(name.c_str(), i);
		i++;
	}

	if (_isHardCoreMode)
	{
		loadPlist(kGuardian_Han);
		loadPlist(kGuardian_Roshi);
		KTools::prepareFileOGG(GuardianEnum::Han);
		KTools::prepareFileOGG(GuardianEnum::Roshi);
	}
	loadPlist(kFlog_Kotetsu);
	loadPlist(kFlog_FemalePain);

	loadPlist(kFlog_Izumo);
	loadPlist(kFlog_Kakashi);

	loadPlist(kFlog_Pain);
	loadPlist(kFlog_Obito);

	KTools::prepareFileOGG("Effect");
	KTools::prepareFileOGG("Ougis");

	setRand();
	int num = rand() % 3 + 1;
	Sprite *tips = Sprite::createWithSpriteFrameName(format("tip{}.png", num).c_str());
	tips->setPosition(Vec2(winSize.width / 2, winSize.height / 2));
	addChild(tips);

	Sprite *loading = Sprite::createWithSpriteFrameName("loading_font.png");
	loading->setPosition(Vec2(winSize.width - 120, 45));
	auto fade = FadeOut::create(1.0f);
	auto fadeseq = RepeatForever::create(newSequence(fade, fade->reverse()));
	addChild(loading);
	loading->runAction(fadeseq);

	scheduleOnce(schedule_selector(LoadLayer::playBGM), 1.0f);
	scheduleOnce(schedule_selector(LoadLayer::onLoadFinish), 3.0f);
}

void LoadLayer::perloadCharIMG(const string &name)
{
	Texture2D::PVRImagesHavePremultipliedAlpha(true);

	auto path = findCharFile(name, name + "_Skill.plist");
	if (fileAda(path.c_str()))
	{
		loadPlist(path);
	}
	// else
	// CCLOG("Not found file %s", path);

	CrashReporter::breadcrumb(("menyiapkan audio " + name).c_str());
	KTools::prepareFileOGG(name);
	CrashReporter::breadcrumb(("audio selesai, cek plist utama " + name).c_str());

	path = findCharFile(name, name + ".plist");
	if (!fileAda(path.c_str()))
	{
		// Tampilkan peringatan alih-alih langsung force close
		CrashReporter::breadcrumb(("PLIST TIDAK ADA: " + path).c_str());
		CrashReporter::warn(format("Plist utama karakter tidak ditemukan:\n{}", path));
		return;
	}
	loadPlist(path);
	CrashReporter::breadcrumb(("mencari plist tambahan " + name).c_str());
	// Multi plist: semua plist tambahan milik karakter dimuat otomatis
	for (const auto &extra : getExtraPlists(name))
	{
		loadPlist(extra);
	}
	// Add extra sprites
	if (name == HeroEnum::Jiraiya)
	{
		loadPlist(mk_ninja_plist("SageJiraiya"));
		KTools::prepareFileOGG(HeroEnum::SageJiraiya);
	}
	else if (name == HeroEnum::Kankuro)
	{
		loadPlist(mk_kugutsu_plist("Karasu"));
		loadPlist(mk_kugutsu_plist("Sanshouuo"));
		loadPlist(mk_kugutsu_plist("Saso"));
	}
	else if (name == HeroEnum::Chiyo)
	{
		loadPlist(mk_kugutsu_plist("Parents"));
	}
	else if (name == HeroEnum::Kakuzu)
	{
		loadPlist(mk_kugutsu_plist("MaskRaiton"));
		loadPlist(mk_kugutsu_plist("MaskFuton"));
		loadPlist(mk_kugutsu_plist("MaskKaton"));
	}
	else if (name == HeroEnum::Naruto)
	{
		loadPlist(mk_ninja_plist("RikudoNaruto"));
		loadPlist(mk_ninja_plist("SageNaruto"));
		loadPlist(mk_kuchiyose_plist("Kurama"));
		KTools::prepareFileOGG(HeroEnum::SageNaruto);
		KTools::prepareFileOGG(HeroEnum::RikudoNaruto);
	}
	else if (name == HeroEnum::Lee)
	{
		loadPlist(mk_ninja_plist("RockLee"));
	}
	else if (name == HeroEnum::Tsunade)
	{
		loadPlist(mk_kuchiyose_plist("Slug"));
	}
	else if (name == HeroEnum::Kakashi)
	{
		loadPlist(mk_kuchiyose_plist("DogWall"));
	}
	else if (name == HeroEnum::Deidara)
	{
		loadPlist(mk_kuchiyose_plist("Centipede"));
	}
	else if (name == HeroEnum::Pain)
	{
		loadPlist(mk_ninja_plist("AnimalPath"));
		loadPlist(mk_ninja_plist("AsuraPath"));
		loadPlist(mk_ninja_plist("NarakaPath"));
		// loadPlist(mk_ninja_plist("HumanPath"));
		// loadPlist(mk_ninja_plist("PertaPath"));
		loadPlist(mk_ninja_plist("Nagato"));
		KTools::prepareFileOGG(HeroEnum::Nagato);
	}
	else if (name == HeroEnum::Sasuke)
	{
		loadPlist(mk_ninja_plist("ImmortalSasuke"));
		KTools::prepareFileOGG(HeroEnum::ImmortalSasuke);
	}
	else if (name == HeroEnum::Kiba)
	{
		loadPlist(mk_kuchiyose_plist("Akamaru"));
	}
}

void LoadLayer::unloadCharIMG(CharacterBase *c)
{
	// Wayang (kugutsu) seperti Parents tidak punya plist di Unit/Ninja/<nama>/;
	// plist-nya dilepas lewat cabang karakter pemiliknya (Kankuro, Chiyo, dll)
	if (c == nullptr || c->isClone() || c->isSummon() || c->isKugutsu())
	{
		return;
	}

	auto name = c->getName();
	auto path = findCharFile(name, name + ".plist");
	unloadPlist(path);
	// Plist skill karakter (dimuat di perloadCharIMG)
	unloadPlist(findCharFile(name, name + "_Skill.plist"));
	// Multi plist: semua plist tambahan milik karakter dimuat otomatis
	for (const auto &extra : getExtraPlists(name))
		unloadPlist(extra);

	if (c->isPlayerOrCom())
	{
		KTools::prepareFileOGG(name, true);
	}

	if (name == HeroEnum::Jiraiya)
	{
		unloadPlist(mk_ninja_plist("SageJiraiya"));
		KTools::prepareFileOGG(HeroEnum::SageJiraiya, true);
	}
	else if (name == HeroEnum::Kankuro)
	{
		unloadPlist(mk_kugutsu_plist("Karasu"));
		unloadPlist(mk_kugutsu_plist("Sanshouuo"));
		unloadPlist(mk_kugutsu_plist("Saso"));
	}
	else if (name == HeroEnum::Chiyo)
	{
		unloadPlist(mk_kugutsu_plist("Parents"));
	}
	else if (name == HeroEnum::Kakuzu)
	{
		unloadPlist(mk_kugutsu_plist("MaskFuton"));
		unloadPlist(mk_kugutsu_plist("MaskRaiton"));
		unloadPlist(mk_kugutsu_plist("MaskKaton"));
	}
	else if (name == HeroEnum::Naruto)
	{
		unloadPlist(mk_ninja_plist("SageNaruto"));
		unloadPlist(mk_kuchiyose_plist("Kurama"));
		unloadPlist(mk_ninja_plist("RikudoNaruto"));
		KTools::prepareFileOGG(HeroEnum::SageNaruto, true);
		KTools::prepareFileOGG(HeroEnum::RikudoNaruto, true);
	}
	else if (name == HeroEnum::Tsunade)
	{
		unloadPlist(mk_kuchiyose_plist("Slug"));
	}
	else if (name == HeroEnum::Kakashi)
	{
		unloadPlist(mk_kuchiyose_plist("DogWall"));
	}
	else if (name == HeroEnum::Deidara)
	{
		unloadPlist(mk_kuchiyose_plist("Centipede"));
	}
	else if (name == HeroEnum::Kiba)
	{
		unloadPlist(mk_kuchiyose_plist("Akamaru"));
	}
	else if (name == HeroEnum::RockLee)
	{
		unloadPlist(mk_ninja_plist("Lee"));
	}
	else if (name == HeroEnum::Lee)
	{
		unloadPlist(mk_ninja_plist("RockLee"));
	}
	else if (name == HeroEnum::Sasuke)
	{
		KTools::prepareFileOGG(HeroEnum::ImmortalSasuke, true);
		unloadPlist(mk_ninja_plist("ImmortalSasuke"));
	}
	else if (name == HeroEnum::Pain)
	{
		KTools::prepareFileOGG(HeroEnum::Nagato, true);
		unloadPlist(mk_ninja_plist("AnimalPath"));
		unloadPlist(mk_ninja_plist("AsuraPath"));
		unloadPlist(mk_ninja_plist("NarakaPath"));
		// loadPlist(mk_ninja_plist("HumanPath"));
		// loadPlist(mk_ninja_plist("PertaPath"));
		unloadPlist(mk_ninja_plist("Nagato"));
	}
	else if (name == HeroEnum::Nagato)
	{
		unloadPlist(mk_ninja_plist("AnimalPath"));
		unloadPlist(mk_ninja_plist("AsuraPath"));
		unloadPlist(mk_ninja_plist("NarakaPath"));
	}
}

// Dipakai StartMenu.cpp: true = bersihkan cache tekstur setelah kembali dari match
bool g_needTextureCleanup = false;

void LoadLayer::unloadAllCharsIMG(const vector<Hero *> &players)
{
	vector<string> unloadVector(players.size());
	for (auto player : players)
	{
		auto name = player->getName();
		if (std::find(unloadVector.begin(), unloadVector.end(), name) == unloadVector.end())
		{
			unloadCharIMG(player);
			unloadVector.push_back(name);
		}
	}

	// Prajurit (guardian sudah dilepas di GameLayer::onLeft)
	unloadPlist(kFlog_Kotetsu);
	unloadPlist(kFlog_FemalePain);
	unloadPlist(kFlog_Izumo);
	unloadPlist(kFlog_Kakashi);
	unloadPlist(kFlog_Pain);
	unloadPlist(kFlog_Obito);

	// Minta menu utama membersihkan cache saat tampil (tidak dibersihkan di sini
	// karena layar hasil match masih memakai frame dan tekstur)
	g_needTextureCleanup = true;
}

void LoadLayer::setLoadingAnimation(const char *player, int index)
{
	CrashReporter::breadcrumb(format("animasi loading {}", player).c_str());
	if (!CCSpriteFrameCache::sharedSpriteFrameCache()->spriteFrameByName(format("{}_Walk_01", player).c_str()))
	{
		auto base = format("Unit/Ninja/{}/{}", player, player);
		CrashReporter::breadcrumb(format("frame {}_Walk_01 kosong; plist={} pvr={} png={}", player,
										 (int)fileAda((base + ".plist").c_str()),
										 (int)fileAda((base + ".pvr.ccz").c_str()),
										 (int)fileAda((base + ".png").c_str()))
									  .c_str());
	}
	else
		CrashReporter::breadcrumb(format("frame {} ada, membuat animasi", player).c_str());
	auto loadingAvator = Sprite::createWithSpriteFrameName(format("{}_Walk_01", player).c_str());
	loadingAvator->setFlipX(true);
	loadingAvator->setPosition(Vec2(winSize.width - 100 + index * 16, 30));
	loadingAvator->setAnchorPoint(Vec2(0, 0));

	// FIXME: Use the other way get animation frame count
	ssize_t frameCount = is_same(player, HeroEnum::Konan) ? 1 : 7;
	Vector<SpriteFrame *> animeFrames(frameCount);
	for (int i = 1; i < frameCount; i++)
	{
		auto frame = getSpriteFrame("{}_Walk_{:02d}", player, i);
		animeFrames.pushBack(frame);
	}

	auto tempAnimation = Animation::createWithSpriteFrames(animeFrames, 1.0f / 10.0f);
	auto tempAction = Animate::create(tempAnimation);
	auto animAction = RepeatForever::create(tempAction);

	addChild(loadingAvator);
	loadingAvator->runAction(animAction);
}

void LoadLayer::playBGM(float dt)
{
	SimpleAudioEngine::sharedEngine()->playBackgroundMusic(LOADING_MUSIC, false);
}

void LoadLayer::preloadAudio()
{
	auto bg_src = _enableGear ? "blue_bg.png" : "red_bg.png";
	Sprite *bgSprite = Sprite::create(bg_src);

	FULL_SCREEN_SPRITE(bgSprite);
	bgSprite->setAnchorPoint(Vec2(0, 0));
	bgSprite->setPosition(Vec2(0, 0));
	addChild(bgSprite, -5);

	preloadIMG();
}

void LoadLayer::onLoadFinish(float dt)
{
	CrashReporter::breadcrumb("membuat scene match");
	Scene *gameScene = Scene::create();

	_hudLayer = HudLayer::create();

	_gameLayer = GameLayer::create();
	_gameLayer->setHudLayer(_hudLayer);
	_gameLayer->setTotalKills(0);
	_gameLayer->setTotalTime(0);
	_gameLayer->initHeros();

	_bgLayer = BGLayer::create();
	_bgLayer->initBg(_gameLayer->mapId);

	_hudLayer->initHeroInterface();
	_gameLayer->invokeAllCallbacks();

	gameScene->addChild(_bgLayer, kBgOrder);
	gameScene->addChild(_gameLayer, kGameLayerOrder);
	gameScene->addChild(_hudLayer, kHudLayerOrder);

	// Beri waktu decode suara sebelum match dimulai. Suara dimuat Android secara asinkron
	// (saat animasi karakter dibuat di atas), jadi tanpa jeda ini serangan pertama masih senyap.
	// Ubah angkanya sesuai kebutuhan: makin banyak suara, makin besar angka yang diperlukan.
	const float kSoundWarmupSeconds = 1.5f;

	gameScene->retain(); // scene harus tetap hidup selama jeda
	auto warmupDelay = DelayTime::create(kSoundWarmupSeconds);
	auto startMatch = CallFunc::create([gameScene]() {
		Director::sharedDirector()->replaceScene(TransitionFade::create(0.5f, gameScene));
		gameScene->release();
	});
	runAction(Sequence::create(warmupDelay, startMatch, nullptr));
}
