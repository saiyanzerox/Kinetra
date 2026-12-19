//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Client-side Discord Rich Presence wrapper and LuaJIT bindings.
//
//=============================================================================//

#ifndef KINETRA_DISCORD_RPC_H
#define KINETRA_DISCORD_RPC_H

#ifdef _WIN32
#pragma once
#endif

class CKinetraLuaState;

//-----------------------------------------------------------------------------
// Purpose: Manages Discord RPC connection lifecycle and presence updates.
//-----------------------------------------------------------------------------
class CKinetraDiscordRPC
{
public:
	CKinetraDiscordRPC();
	~CKinetraDiscordRPC();

	bool		Init( const char *pszAppId, bool bAutoRegister = true, const char *pszSteamId = NULL );
	void		Shutdown();
	void		RunCallbacks();
	void		ClearPresence();

	bool		IsInitialized() const { return m_bInitialized; }
	bool		IsConnected() const { return m_bConnected; }

	void		RegisterLuaBindings( CKinetraLuaState &lua );

private:
	static void	OnReady( const struct DiscordUser *pUser );
	static void	OnDisconnected( int nErrorCode, const char *pszMessage );
	static void	OnErrored( int nErrorCode, const char *pszMessage );

	friend int	Lua_Discord_Init( struct lua_State *L );
	friend int	Lua_Discord_Shutdown( struct lua_State *L );
	friend int	Lua_Discord_IsInitialized( struct lua_State *L );
	friend int	Lua_Discord_IsConnected( struct lua_State *L );
	friend int	Lua_Discord_RunCallbacks( struct lua_State *L );
	friend int	Lua_Discord_ClearPresence( struct lua_State *L );
	friend int	Lua_Discord_SetPresence( struct lua_State *L );
	friend int	Lua_Discord_GetUser( struct lua_State *L );

	bool		m_bInitialized;
	bool		m_bConnected;
	bool		m_bHasUser;
	char		m_szAppId[64];

	char		m_szUserId[64];
	char		m_szUsername[128];
	char		m_szDiscriminator[16];
	char		m_szAvatar[128];
};

CKinetraDiscordRPC &KinetraDiscord();

#endif // KINETRA_DISCORD_RPC_H
