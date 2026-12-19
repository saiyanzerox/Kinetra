//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Client-side Discord Rich Presence wrapper and LuaJIT bindings.
//
//=============================================================================//

#include "cbase.h"
#include "kinetra_discord_rpc.h"
#include "kinetra_lua.h"
#include "discord_rpc.h"
#include "lua.hpp"
#include <time.h>

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

static CKinetraDiscordRPC g_KinetraDiscordRPC;

CKinetraDiscordRPC &KinetraDiscord()
{
	return g_KinetraDiscordRPC;
}

CKinetraDiscordRPC::CKinetraDiscordRPC()
	: m_bInitialized( false )
	, m_bConnected( false )
	, m_bHasUser( false )
{
	m_szAppId[0] = '\0';
	m_szUserId[0] = '\0';
	m_szUsername[0] = '\0';
	m_szDiscriminator[0] = '\0';
	m_szAvatar[0] = '\0';
}

CKinetraDiscordRPC::~CKinetraDiscordRPC()
{
	Shutdown();
}

void CKinetraDiscordRPC::OnReady( const DiscordUser *pUser )
{
	g_KinetraDiscordRPC.m_bConnected = true;
	if ( pUser )
	{
		g_KinetraDiscordRPC.m_bHasUser = true;
		V_strncpy( g_KinetraDiscordRPC.m_szUserId, pUser->userId ? pUser->userId : "", sizeof( g_KinetraDiscordRPC.m_szUserId ) );
		V_strncpy( g_KinetraDiscordRPC.m_szUsername, pUser->username ? pUser->username : "", sizeof( g_KinetraDiscordRPC.m_szUsername ) );
		V_strncpy( g_KinetraDiscordRPC.m_szDiscriminator, pUser->discriminator ? pUser->discriminator : "", sizeof( g_KinetraDiscordRPC.m_szDiscriminator ) );
		V_strncpy( g_KinetraDiscordRPC.m_szAvatar, pUser->avatar ? pUser->avatar : "", sizeof( g_KinetraDiscordRPC.m_szAvatar ) );

		Msg( "[Kinetra/Discord] Connected as %s (%s)\n",
			g_KinetraDiscordRPC.m_szUsername,
			g_KinetraDiscordRPC.m_szUserId );
	}
	else
	{
		Msg( "[Kinetra/Discord] Connected.\n" );
	}
}

void CKinetraDiscordRPC::OnDisconnected( int nErrorCode, const char *pszMessage )
{
	g_KinetraDiscordRPC.m_bConnected = false;
	Msg( "[Kinetra/Discord] Disconnected (%d): %s\n", nErrorCode, pszMessage ? pszMessage : "" );
}

void CKinetraDiscordRPC::OnErrored( int nErrorCode, const char *pszMessage )
{
	Warning( "[Kinetra/Discord] Error (%d): %s\n", nErrorCode, pszMessage ? pszMessage : "" );
}

bool CKinetraDiscordRPC::Init( const char *pszAppId, bool bAutoRegister, const char *pszSteamId )
{
	if ( !pszAppId || !pszAppId[0] )
	{
		Warning( "[Kinetra/Discord] Init failed: application ID is empty.\n" );
		return false;
	}

	if ( m_bInitialized )
	{
		if ( V_strcmp( m_szAppId, pszAppId ) == 0 )
			return true;

		Shutdown();
	}

	DiscordEventHandlers handlers;
	memset( &handlers, 0, sizeof( handlers ) );
	handlers.ready = OnReady;
	handlers.disconnected = OnDisconnected;
	handlers.errored = OnErrored;

	V_strncpy( m_szAppId, pszAppId, sizeof( m_szAppId ) );
	m_bConnected = false;
	m_bHasUser = false;

	Discord_Initialize( m_szAppId, &handlers, bAutoRegister ? 1 : 0, ( pszSteamId && pszSteamId[0] ) ? pszSteamId : NULL );
	m_bInitialized = true;

	Msg( "[Kinetra/Discord] Initialized with App ID %s\n", m_szAppId );
	return true;
}

void CKinetraDiscordRPC::Shutdown()
{
	if ( !m_bInitialized )
		return;

	Discord_ClearPresence();
	Discord_Shutdown();

	m_bInitialized = false;
	m_bConnected = false;
	m_bHasUser = false;
	m_szAppId[0] = '\0';
	Msg( "[Kinetra/Discord] Shutdown.\n" );
}

void CKinetraDiscordRPC::RunCallbacks()
{
	if ( m_bInitialized )
	{
		Discord_RunCallbacks();
	}
}

void CKinetraDiscordRPC::ClearPresence()
{
	if ( m_bInitialized )
	{
		Discord_ClearPresence();
	}
}

//-----------------------------------------------------------------------------
// Lua helpers & bindings
//-----------------------------------------------------------------------------

static void ReadOptionalStringField( lua_State *L, int nTableIdx, const char *pszKey, CUtlString &out, const char *&pOutPtr )
{
	lua_getfield( L, nTableIdx, pszKey );
	if ( lua_isstring( L, -1 ) )
	{
		out = lua_tostring( L, -1 );
		pOutPtr = out.Get();
	}
	lua_pop( L, 1 );
}

static int Lua_Discord_Init( lua_State *L )
{
	const char *pszAppId = luaL_checkstring( L, 1 );
	const bool bAutoRegister = lua_isnoneornil( L, 2 ) ? true : ( lua_toboolean( L, 2 ) != 0 );
	const char *pszSteamId = luaL_optstring( L, 3, NULL );

	lua_pushboolean( L, g_KinetraDiscordRPC.Init( pszAppId, bAutoRegister, pszSteamId ) ? 1 : 0 );
	return 1;
}

static int Lua_Discord_Shutdown( lua_State *L )
{
	g_KinetraDiscordRPC.Shutdown();
	return 0;
}

static int Lua_Discord_IsInitialized( lua_State *L )
{
	lua_pushboolean( L, g_KinetraDiscordRPC.IsInitialized() ? 1 : 0 );
	return 1;
}

static int Lua_Discord_IsConnected( lua_State *L )
{
	lua_pushboolean( L, g_KinetraDiscordRPC.IsConnected() ? 1 : 0 );
	return 1;
}

static int Lua_Discord_RunCallbacks( lua_State *L )
{
	g_KinetraDiscordRPC.RunCallbacks();
	return 0;
}

static int Lua_Discord_ClearPresence( lua_State *L )
{
	g_KinetraDiscordRPC.ClearPresence();
	return 0;
}

static int Lua_Discord_SetPresence( lua_State *L )
{
	luaL_checktype( L, 1, LUA_TTABLE );
	if ( !g_KinetraDiscordRPC.IsInitialized() )
	{
		lua_pushboolean( L, 0 );
		return 1;
	}

	CUtlString strState, strDetails, strLargeKey, strLargeText, strSmallKey, strSmallText;
	CUtlString strPartyId, strMatchSecret, strJoinSecret, strSpectateSecret;

	DiscordRichPresence presence;
	memset( &presence, 0, sizeof( presence ) );

	ReadOptionalStringField( L, 1, "state", strState, presence.state );
	ReadOptionalStringField( L, 1, "details", strDetails, presence.details );
	ReadOptionalStringField( L, 1, "largeImageKey", strLargeKey, presence.largeImageKey );
	ReadOptionalStringField( L, 1, "largeImageText", strLargeText, presence.largeImageText );
	ReadOptionalStringField( L, 1, "smallImageKey", strSmallKey, presence.smallImageKey );
	ReadOptionalStringField( L, 1, "smallImageText", strSmallText, presence.smallImageText );
	ReadOptionalStringField( L, 1, "partyId", strPartyId, presence.partyId );
	ReadOptionalStringField( L, 1, "matchSecret", strMatchSecret, presence.matchSecret );
	ReadOptionalStringField( L, 1, "joinSecret", strJoinSecret, presence.joinSecret );
	ReadOptionalStringField( L, 1, "spectateSecret", strSpectateSecret, presence.spectateSecret );

	lua_getfield( L, 1, "startTimestamp" );
	if ( lua_isboolean( L, -1 ) && lua_toboolean( L, -1 ) )
	{
		presence.startTimestamp = static_cast<int64_t>( ::time( NULL ) );
	}
	else if ( lua_isnumber( L, -1 ) )
	{
		presence.startTimestamp = static_cast<int64_t>( lua_tonumber( L, -1 ) );
	}
	lua_pop( L, 1 );

	lua_getfield( L, 1, "endTimestamp" );
	if ( lua_isnumber( L, -1 ) )
	{
		presence.endTimestamp = static_cast<int64_t>( lua_tonumber( L, -1 ) );
	}
	lua_pop( L, 1 );

	lua_getfield( L, 1, "partySize" );
	if ( lua_isnumber( L, -1 ) )
	{
		presence.partySize = static_cast<int>( lua_tointeger( L, -1 ) );
	}
	lua_pop( L, 1 );

	lua_getfield( L, 1, "partyMax" );
	if ( lua_isnumber( L, -1 ) )
	{
		presence.partyMax = static_cast<int>( lua_tointeger( L, -1 ) );
	}
	lua_pop( L, 1 );

	lua_getfield( L, 1, "instance" );
	if ( lua_isboolean( L, -1 ) )
	{
		presence.instance = lua_toboolean( L, -1 ) ? 1 : 0;
	}
	else if ( lua_isnumber( L, -1 ) )
	{
		presence.instance = static_cast<int8_t>( lua_tointeger( L, -1 ) );
	}
	lua_pop( L, 1 );

	Discord_UpdatePresence( &presence );
	lua_pushboolean( L, 1 );
	return 1;
}

static int Lua_Discord_GetUser( lua_State *L )
{
	if ( !g_KinetraDiscordRPC.m_bHasUser )
	{
		lua_pushnil( L );
		return 1;
	}

	lua_newtable( L );
	lua_pushstring( L, g_KinetraDiscordRPC.m_szUserId );
	lua_setfield( L, -2, "userId" );
	lua_pushstring( L, g_KinetraDiscordRPC.m_szUsername );
	lua_setfield( L, -2, "username" );
	lua_pushstring( L, g_KinetraDiscordRPC.m_szDiscriminator );
	lua_setfield( L, -2, "discriminator" );
	lua_pushstring( L, g_KinetraDiscordRPC.m_szAvatar );
	lua_setfield( L, -2, "avatar" );
	return 1;
}

void CKinetraDiscordRPC::RegisterLuaBindings( CKinetraLuaState &lua )
{
	lua_State *L = lua.GetState();
	if ( !L )
		return;

	static const luaL_Reg s_DiscordFuncs[] =
	{
		{ "Init",			Lua_Discord_Init },
		{ "Shutdown",		Lua_Discord_Shutdown },
		{ "IsInitialized",	Lua_Discord_IsInitialized },
		{ "IsConnected",	Lua_Discord_IsConnected },
		{ "RunCallbacks",	Lua_Discord_RunCallbacks },
		{ "ClearPresence",	Lua_Discord_ClearPresence },
		{ "SetPresence",	Lua_Discord_SetPresence },
		{ "GetUser",		Lua_Discord_GetUser },
		{ NULL, NULL }
	};

	lua_getglobal( L, "kinetra" );
	if ( lua_istable( L, -1 ) )
	{
		lua_newtable( L );
		luaL_register( L, NULL, s_DiscordFuncs );
		lua_setfield( L, -2, "discord" );
	}
	lua_pop( L, 1 );

	// Flat convenience aliases on `kinetra` as well.
	lua.RegisterKinetraFunction( "DiscordInit", Lua_Discord_Init );
	lua.RegisterKinetraFunction( "DiscordSetPresence", Lua_Discord_SetPresence );
	lua.RegisterKinetraFunction( "DiscordClearPresence", Lua_Discord_ClearPresence );
	lua.RegisterKinetraFunction( "DiscordShutdown", Lua_Discord_Shutdown );
}
