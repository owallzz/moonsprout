/* Co-op story (docs/COOP_STORY.md, PORT_PLAN.md M6): player 2 plays Louie (later the President) in
 * story mode, in split screen.
 *
 * Included by p2_host.h, so every C++ game file sees it through types.h. Game code calls these only
 * from PC_ONLY / PC_SWITCH edits. While game.coopStory is off or player 2 has no controller, every
 * function returns the stock value or does nothing.
 *
 * The split is the game's own player mode NAVIID_Multiplayer (setPlayerMode), which story mode never
 * uses otherwise. While it is up, GameSystem::isMultiplayerMode() is true in story mode as well, so
 * the 2-Player Challenge code paths for two viewports, two controllers and no captain switch apply.
 * Cutscenes, the captain-down scene and the end of the day play full screen, as in 2-Player Challenge.
 */
#ifndef P2_COOP_H
#define P2_COOP_H

#ifdef __cplusplus
extern "C" {
#endif
/* The story section is in player mode NAVIID_Multiplayer. Written by p2_coop_on_player_mode. */
extern int gP2CoopSplit;
#ifdef __cplusplus
}

struct Controller;
template <typename T> struct Vector3;
namespace Game {
struct BaseGameSection;
struct Creature;
struct Navi;
struct Piki;
struct SingleGameSection;
} // namespace Game
namespace og { namespace Screen {
struct DataGame;
struct DataNavi;
struct DopingScreen;
struct NaviLifeGauge;
struct PikminCounter;
}} // namespace og::Screen

int p2_coop_active(void); /* co-op is on and player 2 is here, split up or not (a cutscene, one captain down) */
void p2_coop_tick(Game::SingleGameSection* section);                 /* SingleGameSection::doUpdate, before the state */
void p2_coop_on_player_mode(int playerMode);                         /* end of BaseGameSection::setPlayerMode */
void p2_coop_bind(Game::BaseGameSection* section, int playerMode);   /* end of BaseGameSection::setCamController */
void p2_coop_movie_play(Vector3<float>& origin, const char* name, int naviID); /* MoviePlayer::play: picks the captain it is about */
void p2_coop_movie_begin(void);                                      /* MoviePlayer::update, loading: full screen from here */
Controller* p2_coop_menu_pad(Game::SingleGameSection* section);      /* the controller that drives the open menu: its opener's */
Controller* p2_coop_start_pad(Game::SingleGameSection* section);     /* the controller whose START opens the pause menu (stock: P1) */
void p2_coop_start_opened(void);                                     /* it opened, for that controller */
void p2_coop_menu_from(int naviIdx);                                 /* this captain opened an Onion, ship, cave, hole or geyser menu */
int p2_coop_enters_cave(Game::Piki* piki, Game::Creature* cave);     /* in the other captain's squad, and they are at the entrance */
/* The HUD: each player's health and squad at the bottom of their own half. The stock screens become player 2's
 * and player 1's health and extra counter move up by half a screen. Before BloGroup::update. */
void p2_coop_hud(og::Screen::PikminCounter* counter1, og::Screen::PikminCounter* counter2, og::Screen::NaviLifeGauge* gauge1,
                 og::Screen::DopingScreen* sprays, og::Screen::DataGame& game, og::Screen::DataNavi& olimar,
                 og::Screen::DataNavi& louie);
void p2_coop_hud_floor(og::Screen::PikminCounter* counter1, bool finalFloor); /* the cave counter's floor label */
Game::Navi* p2_coop_partner(int naviIdx);                            /* the other captain while the split is up, else nullptr */
#endif /* __cplusplus */
#endif /* P2_COOP_H */
