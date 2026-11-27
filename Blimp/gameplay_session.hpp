#pragma once
#include <vector>
#include <memory>
#include "body.hpp"
#include <event.hpp>
#include <utility.hpp>
#include <unordered_map>
#include <string>
#include <optional>
#include <transform_sync.hpp>
#include "chat.hpp"

class Body;
class Gameobject;
class Player;
class GameState;

struct ClientInitializationData {
	std::string ourUsername;
	TransformSyncId ourSyncId;
};

struct ServerInitializationData {
	std::string username;
	std::optional<std::string> password;
};

class PlayerInfo {
public:
	

	std::string GetUsername();

private:
	friend class GameplaySession;

	std::string username = "[unknown]";

	int id = -1;
	TransformSyncId bodySyncId = 0;
	Player* player = nullptr; // will be nullptr if we're a client and this player isn't us or the server

	// only used on server; client gets player ids from server
	static inline int lastId = 0;

	std::unique_ptr<Body> body;
};

// Stores all the gameplay stuff whose lifetime goes from when you hit host/join to when you shutdown/disconnect.
class GameplaySession {
public:
	// client-only
	GameplaySession(GameState* state, const ClientInitializationData data);

	// server-only
	GameplaySession(GameState* state, const ServerInitializationData data);
	~GameplaySession();

	// sets username of local machine
	void SetUsername(std::string name);

	Chat chat;

	std::vector<std::shared_ptr<Gameobject>> staticObjects;
	std::vector<std::shared_ptr<Gameobject>> dynamicObjects;
	//std::vector<std::unique_ptr<Body>> bodies;

	std::shared_ptr<Camera> worldcam;

	// any connections you want to last for only the duration of the gameplay session should be stored here.
	std::vector<Connection> connections;

	//PlayerInfo& GetLocalPlayerInfo();

	// server only
	IdProvider transformSyncIdProvider;

	GameState* const state;

private:
	// private for security
	// TO FUTURE EMPLOYERS THAT IS A JOKE
	// TODO: don't do this good lord
	std::optional<std::string> password;

	GameplaySession(GameState* state);

	int localPlayerId = -1;
	std::unordered_map<int, PlayerInfo> players;

	constexpr static unsigned USERNAME_IDENTIFICATION_CHANNEL = 1000;
	constexpr static unsigned CLIENT_INITIALIZATION_CHANNEL = 1005;
	constexpr static unsigned DECLARE_PLAYER_CHANNEL = 1006;

	std::unique_ptr<Body> MakeLocalBody(TransformSyncId syncId);
	std::unique_ptr<Body> MakeRemoteBody(TransformSyncId syncId, Player* forWho);
};