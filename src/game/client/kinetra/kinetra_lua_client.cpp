//========= Kinetra Project, Copyright SaiyanZeroX. All rights reserved. ============//
//
// Purpose: Client-side LuaJIT game system, exports, and console commands.
//
//=============================================================================//

#include "cbase.h"
#include "kinetra_lua_client.h"
#include "kinetra_discord_rpc.h"
#include "kinetra_imgui.h"
#include "hud_basechat.h"
#include "hl2mp_hud_chat.h"
#include "igameevents.h"
#include "vguicenterprint.h"
#include "vgui/ISurface.h"
#include <vgui_controls/Controls.h>
#include "client_textmessage.h"
#include "surfinfo.h"
#include "con_nprint.h"

#include "lua.hpp"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"
#include <iinput.h>
#include <cam_thirdperson.h>

static ConVar cl_lua_autoreload( "cl_lua_autoreload", "1", FCVAR_ARCHIVE, "Automatically hot-reload lua mods when files in mods/ change." );

static CKinetraLuaClientSystem g_KinetraLuaClientSystem;

CKinetraLuaClientSystem &KinetraLuaClient()
{
	return g_KinetraLuaClientSystem;
}

// Token Paster (i'm lazy asf)

#define KINETRA_LUA_ENGINE_CALLBACK( fnName ) \
	static int Lua_Client_##fnName( lua_State *L ) { \
		if (engine) engine->fnName(); \
		return 0; \
	}

#define KINETRA_LUA_ENGINE_BOOL( fnName ) \
	static int Lua_Client_##fnName( lua_State *L ) { \
		lua_pushboolean( L, ( engine && engine->fnName() ) ? 1 : 0 ); \
		return 1; \
	}

#define KINETRA_LUA_ENGINE_INT( fnName ) \
	static int Lua_Client_##fnName( lua_State *L ) { \
		lua_pushinteger( L, engine ? engine->fnName() : 0 ); \
		return 1; \
	}

#define KINETRA_LUA_ENGINE_NUMBER( fnName ) \
	static int Lua_Client_##fnName( lua_State *L ) { \
		lua_pushnumber( L, engine ? engine->fnName() : 0.0F ); \
		return 1; \
	}

#define KINETRA_LUA_ENGINE_STR( fnName ) \
	static int Lua_Client_##fnName( lua_State *L ) { \
		const char *pStr = engine ? engine->fnName() : nullptr; \
		if ( !pStr ) { lua_pushnil( L ); return 1; } \
		lua_pushstring( L, pStr ); \
		return 1; \
	}

namespace
{
	Vector KReadVec3(lua_State* L, int baseIdx)
	{
		return Vector(
			static_cast<float>(luaL_checknumber(L, baseIdx)),
			static_cast<float>(luaL_checknumber(L, baseIdx + 1)),
			static_cast<float>(luaL_checknumber(L, baseIdx + 2))
		);
	}

	void KPushVec3(lua_State* L, const Vector& v)
	{
		lua_createtable(L, 0, 3);
		lua_pushnumber(L, v.x); lua_setfield(L, -2, "x");
		lua_pushnumber(L, v.y); lua_setfield(L, -2, "y");
		lua_pushnumber(L, v.z); lua_setfield(L, -2, "z");
	}
	void PushVMatrixTable(lua_State* L, const VMatrix& m)
	{
		lua_createtable(L, 16, 0);
		int idx = 1;
		for (int row = 0; row < 4; ++row)
		{
			for (int col = 0; col < 4; ++col)
			{
				lua_pushnumber(L, static_cast<lua_Number>(m[row][col]));
				lua_rawseti(L, -2, idx++);
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Client C++ -> Lua sample exports
//-----------------------------------------------------------------------------

// Just Tools
static int Lua_Client_Echo( lua_State *L )
{
	const char *pszMessage = luaL_checkstring( L, 1 );
	const int r = luaL_optint( L, 2, 110 );
	const int g = luaL_optint( L, 3, 215 );
	const int b = luaL_optint( L, 4, 255 );
	ConColorMsg( Color( r, g, b, 255 ), "[Kinetra/ClientHUD] %s\n", pszMessage );
	if ( engine && engine->IsInGame() )
	{
		CHudChat *pChat = static_cast<CHudChat *>( gHUD.FindElement( "CHudChat" ) );
		if (pChat) pChat->ChatPrintf( 0, CHAT_FILTER_NONE, "[Lua] %s", pszMessage );
	}
	return 0;
}
static int Lua_Client_CenterPrint( lua_State *L )
{
	const char *pszMessage = luaL_checkstring( L, 1 );
	const int r = luaL_optint( L, 2, 110 );
	const int g = luaL_optint( L, 3, 215 );
	const int b = luaL_optint( L, 4, 255 );
	if (engine && engine->IsInGame() && internalCenterPrint) internalCenterPrint->ColorPrint( r, g, b, 255, const_cast<char *>( pszMessage ) );
	else Msg( "[Kinetra/ClientCenterPrint] %s\n", pszMessage );
	return 0;
}
static int Lua_Client_ChatPrint(lua_State* L)
{
	const char* pszMessage = luaL_checkstring(L, 1);
	if (engine && engine->IsInGame())
	{
		CHudChat* pChat = static_cast<CHudChat*>(gHUD.FindElement("CHudChat"));
		if (pChat) pChat->ChatPrintf(0, CHAT_FILTER_NONE, "%s", pszMessage);
	}
	return 1;
}
static int Lua_Client_GetLocalPlayerName( lua_State *L )
{
	if ( engine && engine->IsInGame() )
	{
		player_info_t pi;
		if ( engine->GetPlayerInfo( engine->GetLocalPlayer(), &pi ) )
		{
			lua_pushstring( L, pi.name );
			return 1;
		}
	}
	lua_pushstring( L, "Menu" );
	return 1;
}
static int Lua_Client_SetHudElementActive(lua_State* L)
{
	const char* pszName = luaL_checkstring(L, 1);
	const bool bEnabled = (lua_toboolean(L, 2) != 0);
	CHudElement* pElem = gHUD.FindElement(pszName);
	if (pElem)
	{
		pElem->SetActive(bEnabled);
		lua_pushboolean(L, 1);
		return 1;
	}
	lua_pushboolean(L, 0);
	return 1;
}

// "IVEngineClient013" @cdll_int.h
static int Lua_Client_GetIntersectingSurfaces(lua_State* L)
{
	if (!engine)
	{
		lua_pushinteger(L, 0);
		lua_createtable(L, 0, 0);
		return 2;
	}
	if (!lua_islightuserdata(L, 1)) return luaL_argerror(L, 1, "expected model_t lightuserdata");
	const model_t* pModel = static_cast<const model_t*>(lua_touserdata(L, 1));
	if (!pModel)
	{
		lua_pushinteger(L, 0);
		lua_createtable(L, 0, 0);
		return 2;
	}
	Vector vCenter(static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3)), static_cast<float>(luaL_checknumber(L, 4)));
	float flRadius = static_cast<float>(luaL_checknumber(L, 5));
	bool bOnlyVisible = (lua_toboolean(L, 6) != 0);
	constexpr int MAX_SURF_INFOS = 64;
	int nMaxInfos = static_cast<int>(luaL_optinteger(L, 7, MAX_SURF_INFOS));
	nMaxInfos = clamp(nMaxInfos, 1, MAX_SURF_INFOS);
	SurfInfo infos[MAX_SURF_INFOS];
	int nCount = engine->GetIntersectingSurfaces(pModel, vCenter, flRadius, bOnlyVisible, infos, nMaxInfos);
	if (nCount < 0) nCount = 0;
	if (nCount > nMaxInfos) nCount = nMaxInfos;
	lua_pushinteger(L, nCount);
	lua_createtable(L, nCount, 0);
	for (int i = 0; i < nCount; ++i)
	{
		const SurfInfo& surf = infos[i];
		unsigned long nVerts = surf.m_nVerts;
		if (nVerts > MAX_SURFINFO_VERTS) nVerts = MAX_SURFINFO_VERTS;
		lua_createtable(L, 0, 4);
		lua_createtable(L, static_cast<int>(nVerts), 0);
		for (unsigned long v = 0; v < nVerts; ++v)
		{
			lua_createtable(L, 0, 3);
			lua_pushnumber(L, surf.m_Verts[v].x); lua_setfield(L, -2, "x");
			lua_pushnumber(L, surf.m_Verts[v].y); lua_setfield(L, -2, "y");
			lua_pushnumber(L, surf.m_Verts[v].z); lua_setfield(L, -2, "z");
			lua_rawseti(L, -2, static_cast<int>(v + 1));
		}
		lua_setfield(L, -2, "verts");
		lua_pushinteger(L, static_cast<lua_Integer>(nVerts));
		lua_setfield(L, -2, "nVerts");
		lua_createtable(L, 0, 3);
		lua_pushnumber(L, surf.m_Plane.m_Normal.x); lua_setfield(L, -2, "x");
		lua_pushnumber(L, surf.m_Plane.m_Normal.y); lua_setfield(L, -2, "y");
		lua_pushnumber(L, surf.m_Plane.m_Normal.z); lua_setfield(L, -2, "z");
		lua_setfield(L, -2, "planeNormal");
		lua_pushnumber(L, surf.m_Plane.m_Dist);
		lua_setfield(L, -2, "planeDist");
		lua_rawseti(L, -2, i + 1);
	}
	return 2;
}
static int Lua_Client_GetLightForPoint(lua_State* L)
{
	Vector pos(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3)));
	bool bClamp = (lua_toboolean(L, 4) != 0);
	Vector light(0.0f, 0.0f, 0.0f);
	if (engine) light = engine->GetLightForPoint(pos, bClamp);
	lua_createtable(L, 0, 3);
	lua_pushnumber(L, light.x); lua_setfield(L, -2, "r");
	lua_pushnumber(L, light.y); lua_setfield(L, -2, "g");
	lua_pushnumber(L, light.z); lua_setfield(L, -2, "b");
	return 1;
}
static int Lua_Client_TraceLineMaterialAndLighting(lua_State* L)
{
	Vector start(static_cast<float>(luaL_checknumber(L, 1)), static_cast<float>(luaL_checknumber(L, 2)), static_cast<float>(luaL_checknumber(L, 3)));
	Vector end(static_cast<float>(luaL_checknumber(L, 4)), static_cast<float>(luaL_checknumber(L, 5)), static_cast<float>(luaL_checknumber(L, 6)));
	Vector diffuseLight(0.0f, 0.0f, 0.0f);
	Vector baseColor(0.0f, 0.0f, 0.0f);
	IMaterial* pMat = nullptr;
	if (engine) pMat = engine->TraceLineMaterialAndLighting(start, end, diffuseLight, baseColor);
	if (pMat)
	{
		lua_createtable(L, 0, 3);
		lua_pushstring(L, pMat->GetName()); lua_setfield(L, -2, "name");
		lua_pushstring(L, pMat->GetTextureGroupName()); lua_setfield(L, -2, "group");
		lua_pushlightuserdata(L, pMat); lua_setfield(L, -2, "ptr");
	}
	else lua_pushnil(L);
	lua_createtable(L, 0, 3);
	lua_pushnumber(L, diffuseLight.x); lua_setfield(L, -2, "r");
	lua_pushnumber(L, diffuseLight.y); lua_setfield(L, -2, "g");
	lua_pushnumber(L, diffuseLight.z); lua_setfield(L, -2, "b");
	lua_createtable(L, 0, 3);
	lua_pushnumber(L, baseColor.x); lua_setfield(L, -2, "r");
	lua_pushnumber(L, baseColor.y); lua_setfield(L, -2, "g");
	lua_pushnumber(L, baseColor.z); lua_setfield(L, -2, "b");
	return 3;
}
static int Lua_Client_ParseFile(lua_State* L)
{
	const char* data = luaL_checkstring(L, 1);
	const char* inputToken = luaL_checkstring(L, 2);
	int maxlen = luaL_checkint(L, 3);
	if (maxlen <= 0) return luaL_argerror(L, 3, "maxlen must be positive");
	if (engine) {
		char* token = new char[maxlen];
		Q_strncpy(token, inputToken, maxlen);
		const char* next = engine->ParseFile(data, token, maxlen);
		lua_pushstring(L, next ? next : "");
		lua_pushlstring(L, token, strnlen(token, maxlen));
		delete[] token;
		return 2;
	}
	return 0;
}
static int Lua_Client_CopyLocalFile(lua_State* L)
{
	const char* source = luaL_checkstring(L, 1);
	const char* destination = luaL_checkstring(L, 2);
	if (engine) engine->CopyLocalFile(source, destination);
	return 0;
}
static int Lua_Client_GetScreenSize(lua_State* L)
{
	int nWide = 0;
	int nTall = 0;
	if (engine) engine->GetScreenSize(nWide, nTall);
	lua_pushinteger(L, nWide);
	lua_pushinteger(L, nTall);
	return 2;
}
static int Lua_Client_ServerCmd(lua_State* L)
{
	const char* szCmdString = luaL_checkstring(L, 1);
	bool bReliable = (lua_toboolean(L, 2) != 0);
	if (engine) engine->ServerCmd(szCmdString, bReliable);
	lua_pushboolean(L, 0);
	return 1;
}
static int Lua_Client_ClientCmd(lua_State* L)
{
	const char* szCmdString = luaL_checkstring(L, 1);
	if (engine) engine->ClientCmd(szCmdString);
	lua_pushboolean(L, 0);
	return 1;
}
static int Lua_Client_GetPlayerInfo(lua_State* L)
{
	int entNum = static_cast<int>(luaL_checkinteger(L, 1));
	if (!engine)
	{
		lua_pushboolean(L, 0);
		return 1;
	}
	player_info_t info;
	Q_memset(&info, 0, sizeof(info));
	if (!engine->GetPlayerInfo(entNum, &info))
	{
		lua_pushboolean(L, 0);
		return 1;
	}
	lua_pushboolean(L, 1);
	lua_createtable(L, 0, 9);
	lua_pushstring(L, info.name);
	lua_setfield(L, -2, "name");
	lua_pushinteger(L, info.userID);
	lua_setfield(L, -2, "userID");
	lua_pushstring(L, info.guid);
	lua_setfield(L, -2, "guid");
	lua_pushnumber(L, static_cast<lua_Number>(info.friendsID));
	lua_setfield(L, -2, "friendsID");
	lua_pushstring(L, info.friendsName);
	lua_setfield(L, -2, "friendsName");
	lua_pushboolean(L, info.fakeplayer ? 1 : 0);
	lua_setfield(L, -2, "fakeplayer");
	lua_pushboolean(L, info.ishltv ? 1 : 0);
	lua_setfield(L, -2, "ishltv");
	lua_createtable(L, MAX_CUSTOM_FILES, 0);
	for (int i = 0; i < MAX_CUSTOM_FILES; ++i)
	{
		lua_pushnumber(L, static_cast<lua_Number>(info.customFiles[i]));
		lua_rawseti(L, -2, i + 1);
	}
	lua_setfield(L, -2, "customFiles");
	lua_pushinteger(L, static_cast<lua_Integer>(info.filesDownloaded));
	lua_setfield(L, -2, "filesDownloaded");
	return 2;
}
static int Lua_Client_GetPlayerForUserID(lua_State* L)
{
	int userID = luaL_checkinteger(L, 1);
	int entityID = 0;
	if (engine) entityID = engine->GetPlayerForUserID(userID);
	lua_pushinteger(L, entityID);
	return 1;
}
static int Lua_Client_TextMessageGet(lua_State* L)
{
	const char* pszName = luaL_checkstring(L, 1);
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	client_textmessage_t* pMsg = engine->TextMessageGet(pszName);
	if (!pMsg)
	{
		lua_pushnil(L);
		return 1;
	}
	lua_createtable(L, 0, 15);
	lua_pushinteger(L, pMsg->effect);
	lua_setfield(L, -2, "effect");
	lua_createtable(L, 0, 4);
	lua_pushinteger(L, pMsg->r1); lua_setfield(L, -2, "r");
	lua_pushinteger(L, pMsg->g1); lua_setfield(L, -2, "g");
	lua_pushinteger(L, pMsg->b1); lua_setfield(L, -2, "b");
	lua_pushinteger(L, pMsg->a1); lua_setfield(L, -2, "a");
	lua_setfield(L, -2, "color1");
	lua_createtable(L, 0, 4);
	lua_pushinteger(L, pMsg->r2); lua_setfield(L, -2, "r");
	lua_pushinteger(L, pMsg->g2); lua_setfield(L, -2, "g");
	lua_pushinteger(L, pMsg->b2); lua_setfield(L, -2, "b");
	lua_pushinteger(L, pMsg->a2); lua_setfield(L, -2, "a");
	lua_setfield(L, -2, "color2");
	lua_pushnumber(L, pMsg->x);
	lua_setfield(L, -2, "x");
	lua_pushnumber(L, pMsg->y);
	lua_setfield(L, -2, "y");
	lua_pushnumber(L, pMsg->fadein);
	lua_setfield(L, -2, "fadein");
	lua_pushnumber(L, pMsg->fadeout);
	lua_setfield(L, -2, "fadeout");
	lua_pushnumber(L, pMsg->holdtime);
	lua_setfield(L, -2, "holdtime");
	lua_pushnumber(L, pMsg->fxtime);
	lua_setfield(L, -2, "fxtime");
	lua_pushstring(L, pMsg->pVGuiSchemeFontName ? pMsg->pVGuiSchemeFontName : "");
	lua_setfield(L, -2, "pVGuiSchemeFontName");
	lua_pushstring(L, pMsg->pName ? pMsg->pName : "");
	lua_setfield(L, -2, "pName");
	lua_pushstring(L, pMsg->pMessage ? pMsg->pMessage : "");
	lua_setfield(L, -2, "pMessage");
	lua_pushboolean(L, pMsg->bRoundedRectBackdropBox ? 1 : 0);
	lua_setfield(L, -2, "bRoundedRectBackdropBox");
	lua_pushnumber(L, pMsg->flBoxSize);
	lua_setfield(L, -2, "flBoxSize");
	lua_createtable(L, 4, 0);
	for (int i = 0; i < 4; ++i)
	{
		lua_pushinteger(L, static_cast<lua_Integer>(pMsg->boxcolor[i]));
		lua_rawseti(L, -2, i + 1);
	}
	lua_setfield(L, -2, "boxcolor");
	return 1;
}
KINETRA_LUA_ENGINE_BOOL(Con_IsVisible)
KINETRA_LUA_ENGINE_INT(GetLocalPlayer)
static int Lua_Client_LoadModel(lua_State* L)
{
	// Incomplete because model_t is forward-declared.
	const char* pName = luaL_checkstring(L, 1);
	bool bProp = (lua_toboolean(L, 2) != 0);
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	const model_t* model = engine->LoadModel(pName, bProp);
	if (!model)
	{
		lua_pushnil(L);
		return 1;
	}
	lua_createtable(L, 0, 4);
	lua_pushboolean(L, 1);
	lua_setfield(L, -2, "valid");
	lua_pushstring(L, pName);
	lua_setfield(L, -2, "pName");
	lua_pushboolean(L, bProp ? 1 : 0);
	lua_setfield(L, -2, "bProp");
	lua_pushlightuserdata(L, const_cast<model_t*>(model));
	lua_setfield(L, -2, "ptr");
	if (modelinfo)
	{
		lua_pushinteger(L, modelinfo->GetModelIndex(pName));
		lua_setfield(L, -2, "index");
		Vector mins, maxs;
		modelinfo->GetModelBounds(model, mins, maxs);
		lua_createtable(L, 0, 3);
		lua_pushnumber(L, mins.x); lua_setfield(L, -2, "x");
		lua_pushnumber(L, mins.y); lua_setfield(L, -2, "y");
		lua_pushnumber(L, mins.z); lua_setfield(L, -2, "z");
		lua_setfield(L, -2, "mins");
		lua_createtable(L, 0, 3);
		lua_pushnumber(L, maxs.x); lua_setfield(L, -2, "x");
		lua_pushnumber(L, maxs.y); lua_setfield(L, -2, "y");
		lua_pushnumber(L, maxs.z); lua_setfield(L, -2, "z");
		lua_setfield(L, -2, "maxs");
	}
	return 1;
}
KINETRA_LUA_ENGINE_NUMBER(Time)
KINETRA_LUA_ENGINE_NUMBER(GetLastTimeStamp)
static int Lua_Client_GetSentence(lua_State* L)
{
	// Incomplete because CAudioSource is forward-declared.
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	if (lua_isnil(L, 1) || !lua_islightuserdata(L, 1))
	{
		lua_pushnil(L);
		return 1;
	}
	CAudioSource* pAudioSource = static_cast<CAudioSource*>(lua_touserdata(L, 1));
	if (!pAudioSource)
	{
		lua_pushnil(L);
		return 1;
	}
	CSentence* pSentence = engine->GetSentence(pAudioSource);
	if (!pSentence)
	{
		lua_pushnil(L);
		return 1;
	}
	lua_createtable(L, 0, 2);
	lua_pushboolean(L, 1);
	lua_setfield(L, -2, "valid");
	lua_pushlightuserdata(L, pSentence);
	lua_setfield(L, -2, "ptr");
	return 1;
}
static int Lua_Client_GetSentenceLength(lua_State* L)
{
	// Incomplete because CAudioSource is forward-declared.
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	if (lua_isnil(L, 1) || !lua_islightuserdata(L, 1))
	{
		lua_pushnil(L);
		return 1;
	}
	CAudioSource* pAudioSource = static_cast<CAudioSource*>(lua_touserdata(L, 1));
	if (!pAudioSource)
	{
		lua_pushnil(L);
		return 1;
	}
	float length = engine->GetSentenceLength(pAudioSource);
	lua_createtable(L, 0, 2);
	lua_pushboolean(L, 1);
	lua_setfield(L, -2, "valid");
	lua_pushnumber(L, length);
	lua_setfield(L, -2, "length");
	return 1;
}
static int Lua_Client_IsStreaming(lua_State* L)
{
	// Incomplete because CAudioSource is forward-declared.
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	if (lua_isnil(L, 1) || !lua_islightuserdata(L, 1))
	{
		lua_pushnil(L);
		return 1;
	}
	CAudioSource* pAudioSource = static_cast<CAudioSource*>(lua_touserdata(L, 1));
	if (!pAudioSource)
	{
		lua_pushnil(L);
		return 1;
	}
	bool isStreaming = engine->IsStreaming(pAudioSource);
	lua_createtable(L, 0, 2);
	lua_pushboolean(L, 1);
	lua_setfield(L, -2, "valid");
	lua_pushboolean(L, isStreaming);
	lua_setfield(L, -2, "isStreaming");
	return 1;
}
static int Lua_Client_GetViewAngles(lua_State* L)
{
	QAngle angles(0.0f, 0.0f, 0.0f);
	if (engine) engine->GetViewAngles(angles);
	lua_pushnumber(L, static_cast<lua_Number>(angles.x));
	lua_pushnumber(L, static_cast<lua_Number>(angles.y));
	lua_pushnumber(L, static_cast<lua_Number>(angles.z));
	return 3;
}
static int Lua_Client_SetViewAngles(lua_State* L)
{
	float pitch = static_cast<float>(luaL_checknumber(L, 1));
	float yaw = static_cast<float>(luaL_checknumber(L, 2));
	float roll = static_cast<float>(luaL_optnumber(L, 3, 0.0));
	QAngle angles(pitch, yaw, roll);
	if (engine) engine->SetViewAngles(angles);
	return 0;
}
KINETRA_LUA_ENGINE_INT(GetMaxClients)
static int Lua_Client_Key_LookupBinding(lua_State* L)
{
	const char* pszBinding = luaL_checkstring(L, 1);
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	const char* pszKey = engine->Key_LookupBinding(pszBinding);
	if (!pszKey)
	{
		lua_pushnil(L);
		return 1;
	}
	lua_pushstring(L, pszKey);
	return 1;
}
static int Lua_Client_Key_BindingForKey(lua_State* L)
{
	ButtonCode_t code = static_cast<ButtonCode_t>(luaL_checkinteger(L, 1));
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	const char* pszBinding = engine->Key_BindingForKey(code);
	if (!pszBinding)
	{
		lua_pushnil(L);
		return 1;
	}
	lua_pushstring(L, pszBinding);
	return 1;
}
KINETRA_LUA_ENGINE_CALLBACK(StartKeyTrapMode)
static int Lua_Client_CheckDoneKeyTrapping(lua_State* L)
{
	if (!engine)
	{
		lua_pushboolean(L, 0);
		return 1;
	}
	ButtonCode_t code = BUTTON_CODE_INVALID;
	if (!engine->CheckDoneKeyTrapping(code))
	{
		lua_pushboolean(L, 0);
		return 1;
	}
	lua_pushboolean(L, 1);
	lua_pushinteger(L, static_cast<lua_Integer>(code));
	return 2;
}
KINETRA_LUA_ENGINE_BOOL(IsInGame)
KINETRA_LUA_ENGINE_BOOL(IsConnected)
KINETRA_LUA_ENGINE_BOOL(IsDrawingLoadingImage)
static int Lua_Client_Con_NPrintf(lua_State* L)
{
	int pos = static_cast<int>(luaL_checkinteger(L, 1));
	const char* pszText = luaL_checkstring(L, 2);
	if (engine) engine->Con_NPrintf(pos, "%s", pszText);
	return 0;
}
static int Lua_Client_Con_NXPrintf(lua_State* L)
{
	luaL_checktype(L, 1, LUA_TTABLE);
	const char* pszText = luaL_checkstring(L, 2);
	if (!engine) return 0;
	con_nprint_s info;
	Q_memset(&info, 0, sizeof(info));
	lua_getfield(L, 1, "index");
	if (lua_isnumber(L, -1)) info.index = static_cast<int>(lua_tointeger(L, -1));
	lua_pop(L, 1);
	lua_getfield(L, 1, "time_to_live");
	if (lua_isnumber(L, -1)) info.time_to_live = static_cast<float>(lua_tonumber(L, -1));
	lua_pop(L, 1);
	lua_getfield(L, 1, "fixed_width_font");
	if (lua_isboolean(L, -1)) info.fixed_width_font = (lua_toboolean(L, -1) != 0);
	lua_pop(L, 1);
	info.color[0] = 1.0f;
	info.color[1] = 1.0f;
	info.color[2] = 1.0f;
	lua_getfield(L, 1, "color");
	if (lua_istable(L, -1))
	{
		auto readChannel = [L](const char* key, int index) -> float
			{
				lua_getfield(L, -1, key);
				if (lua_isnumber(L, -1))
				{
					float val = static_cast<float>(lua_tonumber(L, -1));
					lua_pop(L, 1);
					return clamp(val, 0.0f, 1.0f);
				}
				lua_pop(L, 1);
				lua_rawgeti(L, -1, index);
				if (lua_isnumber(L, -1))
				{
					float val = static_cast<float>(lua_tonumber(L, -1));
					lua_pop(L, 1);
					return clamp(val, 0.0f, 1.0f);
				}
				lua_pop(L, 1);
				return 1.0f;
			};
		info.color[0] = readChannel("r", 1);
		info.color[1] = readChannel("g", 2);
		info.color[2] = readChannel("b", 3);
	}
	lua_pop(L, 1);
	engine->Con_NXPrintf(&info, "%s", pszText);
	return 0;
}
static int Lua_Client_IsBoxVisible(lua_State* L)
{
	Vector mins = KReadVec3(L, 1);
	Vector maxs = KReadVec3(L, 4);
	int res = engine ? engine->IsBoxVisible(mins, maxs) : 0;
	lua_pushinteger(L, res);
	return 1;
}
static int Lua_Client_IsBoxInViewCluster(lua_State* L)
{
	Vector mins = KReadVec3(L, 1);
	Vector maxs = KReadVec3(L, 4);
	int res = engine ? engine->IsBoxInViewCluster(mins, maxs) : 0;
	lua_pushinteger(L, res);
	return 1;
}
static int Lua_Client_CullBox(lua_State* L)
{
	Vector mins = KReadVec3(L, 1);
	Vector maxs = KReadVec3(L, 4);
	bool culled = engine ? engine->CullBox(mins, maxs) : false;
	lua_pushboolean(L, culled ? 1 : 0);
	return 1;
}
KINETRA_LUA_ENGINE_CALLBACK(Sound_ExtraUpdate)
KINETRA_LUA_ENGINE_STR(GetGameDirectory)
static int Lua_Client_WorldToScreenMatrix(lua_State* L)
{
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	const VMatrix& mat = engine->WorldToScreenMatrix();
	PushVMatrixTable(L, mat);
	return 1;
}
static int Lua_Client_WorldToViewMatrix(lua_State* L)
{
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	const VMatrix& mat = engine->WorldToViewMatrix();
	PushVMatrixTable(L, mat);
	return 1;
}
static int Lua_Client_GameLumpVersion(lua_State* L)
{
	int lumpId = static_cast<int>(luaL_checkinteger(L, 1));
	int ver = engine ? engine->GameLumpVersion(lumpId) : -1;
	lua_pushinteger(L, ver);
	return 1;
}
static int Lua_Client_GameLumpSize(lua_State* L)
{
	int lumpId = static_cast<int>(luaL_checkinteger(L, 1));
	int size = engine ? engine->GameLumpSize(lumpId) : 0;
	lua_pushinteger(L, size);
	return 1;
}
static int Lua_Client_LoadGameLump(lua_State* L)
{
	int lumpId = static_cast<int>(luaL_checkinteger(L, 1));
	if (!engine)
	{
		lua_pushboolean(L, 0);
		return 1;
	}
	int size = engine->GameLumpSize(lumpId);
	if (size <= 0)
	{
		lua_pushboolean(L, 0);
		return 1;
	}
	constexpr int MAX_LUMP_BYTES = 16 * 1024 * 1024;
	int reqSize = static_cast<int>(luaL_optinteger(L, 2, size));
	if (reqSize <= 0 || reqSize > size || reqSize > MAX_LUMP_BYTES)
	{
		lua_pushboolean(L, 0);
		return 1;
	}
	void* pBuffer = lua_newuserdata(L, static_cast<size_t>(reqSize));
	if (!engine->LoadGameLump(lumpId, pBuffer, reqSize))
	{
		lua_pop(L, 1);
		lua_pushboolean(L, 0);
		return 1;
	}
	lua_pushboolean(L, 1);
	lua_insert(L, -2);
	lua_pushinteger(L, reqSize);
	return 3;
}
KINETRA_LUA_ENGINE_INT(LevelLeafCount)
static int Lua_Client_GetBSPTreeQuery(lua_State* L)
{
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	ISpatialQuery* pQuery = engine->GetBSPTreeQuery();
	if (!pQuery)
	{
		lua_pushnil(L);
		return 1;
	}
	lua_pushlightuserdata(L, pQuery);
	return 1;
}
static int Lua_Client_LinearToGamma(lua_State* L)
{
	float linear[3] = {
		static_cast<float>(luaL_checknumber(L, 1)),
		static_cast<float>(luaL_checknumber(L, 2)),
		static_cast<float>(luaL_checknumber(L, 3))
	};
	float gamma[3] = { 0.0f, 0.0f, 0.0f };
	if (engine) engine->LinearToGamma(linear, gamma);
	lua_pushnumber(L, gamma[0]);
	lua_pushnumber(L, gamma[1]);
	lua_pushnumber(L, gamma[2]);
	return 3;
}
static int Lua_Client_LightStyleValue(lua_State* L)
{
	int style = static_cast<int>(luaL_checkinteger(L, 1));
	float val = engine ? engine->LightStyleValue(style) : 0.0f;
	lua_pushnumber(L, val);
	return 1;
}
static int Lua_Client_ComputeDynamicLighting(lua_State* L)
{
	Vector pt = KReadVec3(L, 1);
	Vector normal;
	const Vector* pNormal = nullptr;
	if (lua_gettop(L) >= 6 && !lua_isnil(L, 4))
	{
		normal = KReadVec3(L, 4);
		pNormal = &normal;
	}
	Vector color(0.0f, 0.0f, 0.0f);
	if (engine) engine->ComputeDynamicLighting(pt, pNormal, color);
	KPushVec3(L, color);
	return 1;
}
static int Lua_Client_GetAmbientLightColor(lua_State* L)
{
	Vector color(0.0f, 0.0f, 0.0f);
	if (engine) engine->GetAmbientLightColor(color);
	KPushVec3(L, color);
	return 1;
}
KINETRA_LUA_ENGINE_INT(GetDXSupportLevel)
KINETRA_LUA_ENGINE_BOOL(SupportsHDR)
static int Lua_Client_Mat_Stub(lua_State* L)
{
	if (!engine) return 0;
	IMaterialSystem* pMatSys = nullptr;
	if (!lua_isnil(L, 1))
	{
		if (!lua_islightuserdata(L, 1))
		{
			return luaL_argerror(L, 1, "expected IMaterialSystem lightuserdata or nil");
		}
		pMatSys = static_cast<IMaterialSystem*>(lua_touserdata(L, 1));
	}
	engine->Mat_Stub(pMatSys);
	return 0;
}
static int Lua_Client_GetChapterName(lua_State* L)
{
	if (!engine) { lua_pushnil(L); return 1; }
	int maxLen = static_cast<int>(luaL_optinteger(L, 1, 256));
	if (maxLen <= 1) { lua_pushnil(L); return 1; }
	CUtlVector<char> buf;
	buf.SetCount(maxLen);
	buf[0] = '\0';
	engine->GetChapterName(buf.Base(), maxLen);
	buf[maxLen - 1] = '\0';
	lua_pushstring(L, buf.Base());
	return 1;
}
KINETRA_LUA_ENGINE_STR(GetLevelName)
KINETRA_LUA_ENGINE_INT(GetLevelVersion)
#if !defined( NO_VOICE )
static int Lua_Client_GetVoiceTweakAPI(lua_State* L)
{
	if (!engine)
	{
		lua_pushnil(L);
		return 1;
	}
	auto pApi = engine->GetVoiceTweakAPI();
	if (!pApi)
	{
		lua_pushnil(L);
		return 1;
	}
	lua_pushlightuserdata(L, reinterpret_cast<void*>(pApi));
	return 1;
}
#endif
KINETRA_LUA_ENGINE_CALLBACK(EngineStats_BeginFrame)
KINETRA_LUA_ENGINE_CALLBACK(EngineStats_EndFrame)
KINETRA_LUA_ENGINE_CALLBACK(FireEvents)
static int Lua_Client_GetLeavesArea(lua_State* L)
{
	luaL_checktype(L, 1, LUA_TTABLE);
	if (!engine) { lua_pushinteger(L, -1); return 1; }
	int nLeaves = static_cast<int>(lua_objlen(L, 1));
	if (nLeaves <= 0) { lua_pushinteger(L, -1); return 1; }
	CUtlVector<int> leaves;
	leaves.SetCount(nLeaves);
	for (int i = 0; i < nLeaves; ++i)
	{
		lua_rawgeti(L, 1, i + 1);
		leaves[i] = static_cast<int>(luaL_optinteger(L, -1, 0));
		lua_pop(L, 1);
	}
	lua_pushinteger(L, engine->GetLeavesArea(leaves.Base(), nLeaves));
	return 1;
}
static int Lua_Client_DoesBoxTouchAreaFrustum(lua_State* L)
{
	Vector mins = KReadVec3(L, 1);
	Vector maxs = KReadVec3(L, 4);
	int area = static_cast<int>(luaL_checkinteger(L, 7));
	bool res = engine ? engine->DoesBoxTouchAreaFrustum(mins, maxs, area) : false;
	lua_pushboolean(L, res ? 1 : 0);
	return 1;
}
static int Lua_Client_SetAudioState(lua_State* L)
{
	if (!engine) return 0;
	if (!lua_islightuserdata(L, 1)) return luaL_argerror(L, 1, "expected AudioState_t lightuserdata");
	const AudioState_t* pState = static_cast<const AudioState_t*>(lua_touserdata(L, 1));
	if (pState) engine->SetAudioState(*pState);
	return 0;
}
static int Lua_Client_SentenceGroupPick(lua_State* L)
{
	int groupIndex = static_cast<int>(luaL_checkinteger(L, 1));
	int bufLen = clamp(static_cast<int>(luaL_optinteger(L, 2, 128)), 2, 512);
	if (!engine) { lua_pushinteger(L, -1); lua_pushstring(L, ""); return 2; }
	char name[512] = { 0 };
	int idx = engine->SentenceGroupPick(groupIndex, name, bufLen);
	name[bufLen - 1] = '\0';
	lua_pushinteger(L, idx);
	lua_pushstring(L, name);
	return 2;
}
static int Lua_Client_SentenceGroupPickSequential(lua_State* L)
{
	int groupIndex = static_cast<int>(luaL_checkinteger(L, 1));
	int sentenceIndex = static_cast<int>(luaL_checkinteger(L, 2));
	int reset = static_cast<int>(luaL_optinteger(L, 3, 0));
	int bufLen = clamp(static_cast<int>(luaL_optinteger(L, 4, 128)), 2, 512);
	if (!engine) { lua_pushinteger(L, -1); lua_pushstring(L, ""); return 2; }
	char name[512] = { 0 };
	int idx = engine->SentenceGroupPickSequential(groupIndex, name, bufLen, sentenceIndex, reset);
	name[bufLen - 1] = '\0';
	lua_pushinteger(L, idx);
	lua_pushstring(L, name);
	return 2;
}
static int Lua_Client_SentenceIndexFromName(lua_State* L)
{
	const char* pName = luaL_checkstring(L, 1);
	lua_pushinteger(L, engine ? engine->SentenceIndexFromName(pName) : -1);
	return 1;
}
static int Lua_Client_SentenceNameFromIndex(lua_State* L)
{
	int idx = static_cast<int>(luaL_checkinteger(L, 1));
	const char* pName = engine ? engine->SentenceNameFromIndex(idx) : nullptr;
	if (!pName) { lua_pushnil(L); return 1; }
	lua_pushstring(L, pName);
	return 1;
}
static int Lua_Client_SentenceGroupIndexFromName(lua_State* L)
{
	const char* pName = luaL_checkstring(L, 1);
	lua_pushinteger(L, engine ? engine->SentenceGroupIndexFromName(pName) : -1);
	return 1;
}
static int Lua_Client_SentenceGroupNameFromIndex(lua_State* L)
{
	int idx = static_cast<int>(luaL_checkinteger(L, 1));
	const char* pName = engine ? engine->SentenceGroupNameFromIndex(idx) : nullptr;
	if (!pName) { lua_pushnil(L); return 1; }
	lua_pushstring(L, pName);
	return 1;
}
static int Lua_Client_SentenceLength(lua_State* L)
{
	int idx = static_cast<int>(luaL_checkinteger(L, 1));
	lua_pushnumber(L, engine ? engine->SentenceLength(idx) : 0.0f);
	return 1;
}
static int Lua_Client_ComputeLighting(lua_State* L)
{
	Vector pt = KReadVec3(L, 1);
	bool bClamp = (lua_toboolean(L, 4) != 0);
	Vector normal;
	const Vector* pNormal = nullptr;
	if (lua_gettop(L) >= 7 && !lua_isnil(L, 5))
	{
		normal = KReadVec3(L, 5);
		pNormal = &normal;
	}
	Vector color(0.0f, 0.0f, 0.0f);
	Vector boxColors[6];
	if (engine) engine->ComputeLighting(pt, pNormal, bClamp, color, boxColors);
	KPushVec3(L, color);
	lua_createtable(L, 6, 0);
	for (int i = 0; i < 6; ++i)
	{
		KPushVec3(L, boxColors[i]);
		lua_rawseti(L, -2, i + 1);
	}
	return 2;
}
static int Lua_Client_ActivateOccluder(lua_State* L)
{
	int idx = static_cast<int>(luaL_checkinteger(L, 1));
	bool active = (lua_toboolean(L, 2) != 0);
	if (engine) engine->ActivateOccluder(idx, active);
	return 0;
}
static int Lua_Client_IsOccluded(lua_State* L)
{
	Vector mins = KReadVec3(L, 1);
	Vector maxs = KReadVec3(L, 4);
	bool res = engine ? engine->IsOccluded(mins, maxs) : false;
	lua_pushboolean(L, res ? 1 : 0);
	return 1;
}
static int Lua_Client_SaveAllocMemory(lua_State* L)
{
	size_t num = static_cast<size_t>(luaL_checkinteger(L, 1));
	size_t size = static_cast<size_t>(luaL_checkinteger(L, 2));
	if (!engine || num == 0 || size == 0) { lua_pushnil(L); return 1; }
	void* pMem = engine->SaveAllocMemory(num, size);
	if (!pMem) { lua_pushnil(L); return 1; }
	lua_pushlightuserdata(L, pMem);
	return 1;
}
static int Lua_Client_SaveFreeMemory(lua_State* L)
{
	if (!engine || lua_isnil(L, 1)) return 0;
	if (!lua_islightuserdata(L, 1)) return luaL_argerror(L, 1, "expected lightuserdata");
	engine->SaveFreeMemory(lua_touserdata(L, 1));
	return 0;
}
static int Lua_Client_GetNetChannelInfo(lua_State* L)
{
	INetChannelInfo* pInfo = engine ? engine->GetNetChannelInfo() : nullptr;
	if (!pInfo) { lua_pushnil(L); return 1; }
	lua_pushlightuserdata(L, pInfo);
	return 1;
}
static int Lua_Client_DebugDrawPhysCollide(lua_State* L)
{
	if (!engine) return 0;
	if (!lua_islightuserdata(L, 1) || !lua_islightuserdata(L, 2) || !lua_islightuserdata(L, 3))
		return luaL_error(L, "DebugDrawPhysCollide expects lightuserdata for collide, material, transform");
	const CPhysCollide* pCollide = static_cast<const CPhysCollide*>(lua_touserdata(L, 1));
	IMaterial* pMat = static_cast<IMaterial*>(lua_touserdata(L, 2));
	matrix3x4_t* pTransform = static_cast<matrix3x4_t*>(lua_touserdata(L, 3));
	color32 color;
	color.r = static_cast<byte>(clamp(luaL_optinteger(L, 4, 255), 0, 255));
	color.g = static_cast<byte>(clamp(luaL_optinteger(L, 5, 255), 0, 255));
	color.b = static_cast<byte>(clamp(luaL_optinteger(L, 6, 255), 0, 255));
	color.a = static_cast<byte>(clamp(luaL_optinteger(L, 7, 255), 0, 255));
	if (pCollide && pMat && pTransform) engine->DebugDrawPhysCollide(pCollide, pMat, *pTransform, color);
	return 0;
}
static int Lua_Client_CheckPoint(lua_State* L)
{
	const char* pName = luaL_checkstring(L, 1);
	if (engine) engine->CheckPoint(pName);
	return 0;
}
KINETRA_LUA_ENGINE_CALLBACK(DrawPortals)
KINETRA_LUA_ENGINE_BOOL(IsPlayingDemo)
KINETRA_LUA_ENGINE_BOOL(IsRecordingDemo)
KINETRA_LUA_ENGINE_BOOL(IsPlayingTimeDemo)
KINETRA_LUA_ENGINE_INT(GetDemoRecordingTick)
KINETRA_LUA_ENGINE_INT(GetDemoPlaybackTick)
KINETRA_LUA_ENGINE_INT(GetDemoPlaybackStartTick)
KINETRA_LUA_ENGINE_INT(GetDemoPlaybackTotalTicks)
KINETRA_LUA_ENGINE_BOOL(IsPaused)
KINETRA_LUA_ENGINE_BOOL(IsTakingScreenshot)
KINETRA_LUA_ENGINE_BOOL(IsHLTV)
KINETRA_LUA_ENGINE_BOOL(IsLevelMainMenuBackground)
KINETRA_LUA_ENGINE_BOOL(IsInEditMode)
KINETRA_LUA_ENGINE_BOOL(IsHammerRunning)
static int Lua_Client_ExecuteClientCmd(lua_State* L)
{
	const char* szCmdString = luaL_checkstring(L, 1);
	if (engine) engine->ExecuteClientCmd(szCmdString);
	lua_pushboolean(L, 0);
	return 1;
}
KINETRA_LUA_ENGINE_BOOL(MapHasHDRLighting)
KINETRA_LUA_ENGINE_INT(GetAppID)
KINETRA_LUA_ENGINE_BOOL(IsLowViolence)
KINETRA_LUA_ENGINE_BOOL(IsSaveInProgress)
KINETRA_LUA_ENGINE_BOOL(IsSkippingPlayback)
KINETRA_LUA_ENGINE_BOOL(IsLoadingDemo)
KINETRA_LUA_ENGINE_BOOL(IsPlayingDemoALocallyRecordedDemo)
static int Lua_Client_GetDemoPlaybackTimeScale(lua_State* L)
{
	lua_pushnumber(L, engine ? engine->GetDemoPlaybackTimeScale() : 1.0f);
	return 1;
}
static int Lua_Client_GetMainMenuBackgroundName(lua_State* L)
{
	if (!engine) { lua_pushnil(L); return 1; }
	char buf[260] = { 0 };
	engine->GetMainMenuBackgroundName(buf, sizeof(buf));
	buf[sizeof(buf) - 1] = '\0';
	lua_pushstring(L, buf);
	return 1;
}
static int Lua_Client_GetVideoModes(lua_State* L)
{
	if (!engine) { lua_pushinteger(L, 0); lua_pushnil(L); return 2; }
	int nCount = 0;
	vmode_s* pModes = nullptr;
	engine->GetVideoModes(nCount, pModes);
	lua_pushinteger(L, nCount);
	if (pModes) lua_pushlightuserdata(L, pModes);
	else lua_pushnil(L);
	return 2;
}
static int Lua_Client_SetOcclusionParameters(lua_State* L)
{
	if (!engine) return 0;
	if (!lua_islightuserdata(L, 1)) return luaL_argerror(L, 1, "expected OcclusionParams_t lightuserdata");
	const OcclusionParams_t* pParams = static_cast<const OcclusionParams_t*>(lua_touserdata(L, 1));
	if (pParams) engine->SetOcclusionParameters(*pParams);
	return 0;
}
static int Lua_Client_GetUILanguage(lua_State* L)
{
	if (!engine) { lua_pushnil(L); return 1; }
	char buf[64] = { 0 };
	engine->GetUILanguage(buf, sizeof(buf));
	buf[sizeof(buf) - 1] = '\0';
	lua_pushstring(L, buf);
	return 1;
}
static int Lua_Client_IsSkyboxVisibleFromPoint(lua_State* L)
{
	Vector pt = KReadVec3(L, 1);
	SkyboxVisibility_t vis = engine ? engine->IsSkyboxVisibleFromPoint(pt) : SKYBOX_NOT_VISIBLE;
	lua_pushinteger(L, static_cast<lua_Integer>(vis));
	return 1;
}
KINETRA_LUA_ENGINE_STR(GetMapEntitiesString)
KINETRA_LUA_ENGINE_NUMBER(GetScreenAspectRatio)
static int Lua_Client_REMOVED_SteamRefreshLogin(lua_State* L) { lua_pushboolean(L, 0); return 1; } // Removed From Source SDK 2013
static int Lua_Client_REMOVED_SteamProcessCall(lua_State* L) { lua_pushboolean(L, 0); return 1; } // Removed From Source SDK 2013
KINETRA_LUA_ENGINE_NUMBER(GetEngineBuildNumber)
KINETRA_LUA_ENGINE_STR(GetProductVersionString)
static int Lua_Client_GrabPreColorCorrectedFrame(lua_State* L)
{
	int x = static_cast<int>(luaL_checkinteger(L, 1));
	int y = static_cast<int>(luaL_checkinteger(L, 2));
	int w = static_cast<int>(luaL_checkinteger(L, 3));
	int h = static_cast<int>(luaL_checkinteger(L, 4));
	if (engine) engine->GrabPreColorCorrectedFrame(x, y, w, h);
	return 0;
}
static int Lua_Client_GetLightForPointFast(lua_State* L)
{
	Vector pos = KReadVec3(L, 1);
	bool bClamp = (lua_toboolean(L, 4) != 0);
	Vector light = engine ? engine->GetLightForPointFast(pos, bClamp) : Vector(0, 0, 0);
	KPushVec3(L, light);
	return 1;
}
static int Lua_Client_ClientCmd_Unrestricted(lua_State* L)
{
	const char* szCmdString = luaL_checkstring(L, 1);
	if (engine) engine->ClientCmd_Unrestricted(szCmdString);
	lua_pushboolean(L, 0);
	return 1;
}
static int Lua_Client_SetRestrictServerCommands(lua_State* L)
{
	if (engine) engine->SetRestrictServerCommands(lua_toboolean(L, 1) != 0);
	return 0;
}
static int Lua_Client_SetRestrictClientCommands(lua_State* L)
{
	if (engine) engine->SetRestrictClientCommands(lua_toboolean(L, 1) != 0);
	return 0;
}
static int Lua_Client_SetOverlayBindProxy(lua_State* L)
{
	int id = static_cast<int>(luaL_checkinteger(L, 1));
	void* pProxy = lua_isnil(L, 2) ? nullptr : lua_touserdata(L, 2);
	if (engine) engine->SetOverlayBindProxy(id, pProxy);
	return 0;
}
static int Lua_Client_CopyFrameBufferToMaterial(lua_State* L)
{
	const char* pName = luaL_checkstring(L, 1);
	lua_pushboolean(L, (engine && engine->CopyFrameBufferToMaterial(pName)) ? 1 : 0);
	return 1;
}
static int Lua_Client_ChangeTeam(lua_State* L)
{
	const char* pTeam = luaL_checkstring(L, 1);
	if (engine) engine->ChangeTeam(pTeam);
	return 0;
}
static int Lua_Client_ReadConfiguration(lua_State* L)
{
	bool readDefault = (lua_toboolean(L, 1) != 0);
	if (engine) engine->ReadConfiguration(readDefault);
	return 0;
}
static int Lua_Client_SetAchievementMgr(lua_State* L)
{
	if (!engine) return 0;
	IAchievementMgr* pMgr = lua_isnil(L, 1) ? nullptr : static_cast<IAchievementMgr*>(lua_touserdata(L, 1));
	engine->SetAchievementMgr(pMgr);
	return 0;
}
static int Lua_Client_GetAchievementMgr(lua_State* L)
{
	IAchievementMgr* pMgr = engine ? engine->GetAchievementMgr() : nullptr;
	if (!pMgr) { lua_pushnil(L); return 1; }
	lua_pushlightuserdata(L, pMgr);
	return 1;
}
KINETRA_LUA_ENGINE_BOOL(MapLoadFailed)
static int Lua_Client_SetMapLoadFailed(lua_State* L)
{
	if (engine) engine->SetMapLoadFailed(lua_toboolean(L, 1) != 0);
	return 0;
}
static int Lua_Client_GetMostRecentSaveGame(lua_State* L)
{
	const char* pName = engine ? engine->GetMostRecentSaveGame() : nullptr;
	if (!pName) { lua_pushnil(L); return 1; }
	lua_pushstring(L, pName);
	return 1;
}
static int Lua_Client_SetMostRecentSaveGame(lua_State* L)
{
	const char* pName = luaL_checkstring(L, 1);
	if (engine) engine->SetMostRecentSaveGame(pName);
	return 0;
}
KINETRA_LUA_ENGINE_CALLBACK(StartXboxExitingProcess)
KINETRA_LUA_ENGINE_NUMBER(OnStorageDeviceAttached)
KINETRA_LUA_ENGINE_CALLBACK(OnStorageDeviceDetached)
KINETRA_LUA_ENGINE_CALLBACK(ResetDemoInterpolation)
static int Lua_Client_SetGamestatsData(lua_State* L)
{
	if (!engine) return 0;
	CGamestatsData* pData = lua_isnil(L, 1) ? nullptr : static_cast<CGamestatsData*>(lua_touserdata(L, 1));
	engine->SetGamestatsData(pData);
	return 0;
}
static int Lua_Client_GetGamestatsData(lua_State* L)
{
	CGamestatsData* pData = engine ? engine->GetGamestatsData() : nullptr;
	if (!pData) { lua_pushnil(L); return 1; }
	lua_pushlightuserdata(L, pData);
	return 1;
}
#if defined( USE_SDL )
static int Lua_Client_GetMouseDelta(lua_State* L)
{
	int dx = 0;
	int dy = 0;
	bool bIgnoreNextMouseDelta = (lua_toboolean(L, 1) != 0);
	if (engine) engine->GetMouseDelta(dx, dy, bIgnoreNextMouseDelta);
	lua_pushinteger(L, static_cast<lua_Integer>(dx));
	lua_pushinteger(L, static_cast<lua_Integer>(dy));
	return 2;
}
#endif
static int Lua_Client_ServerCmdKeyValues(lua_State* L)
{
	if (!engine) return 0;
	if (!lua_islightuserdata(L, 1)) return luaL_argerror(L, 1, "expected KeyValues lightuserdata");
	KeyValues* pKV = static_cast<KeyValues*>(lua_touserdata(L, 1));
	if (pKV) engine->ServerCmdKeyValues(pKV);
	return 0;
}
static int Lua_Client_Key_LookupBindingExact(lua_State* L)
{
	const char* pBinding = luaL_checkstring(L, 1);
	const char* pKey = engine ? engine->Key_LookupBindingExact(pBinding) : nullptr;
	if (!pKey) { lua_pushnil(L); return 1; }
	lua_pushstring(L, pKey);
	return 1;
}
static int Lua_Client_AddPhonemeFile(lua_State* L)
{
	const char* pFile = luaL_checkstring(L, 1);
	if (engine) engine->AddPhonemeFile(pFile);
	return 0;
}
KINETRA_LUA_ENGINE_NUMBER(GetPausedExpireTime)
static int Lua_Client_StartDemoRecording(lua_State* L)
{
	const char* pFile = luaL_checkstring(L, 1);
	const char* pFolder = luaL_optstring(L, 2, nullptr);
	bool ok = engine ? engine->StartDemoRecording(pFile, pFolder) : false;
	lua_pushboolean(L, ok ? 1 : 0);
	return 1;
}
KINETRA_LUA_ENGINE_CALLBACK(StopDemoRecording)
static int Lua_Client_TakeScreenshot(lua_State* L)
{
	const char* pFile = luaL_checkstring(L, 1);
	const char* pFolder = luaL_optstring(L, 2, nullptr);
	if (engine) engine->TakeScreenshot(pFile, pFolder);
	return 0;
}

// "IVEngineClient" @cdll_int.h
static int Lua_Client_GetProtocolVersion(lua_State* L)
{
	uint ver = engine ? engine->GetProtocolVersion() : 0u;
	lua_pushnumber(L, static_cast<lua_Number>(ver));
	return 1;
}
KINETRA_LUA_ENGINE_BOOL(IsWindowedMode)
KINETRA_LUA_ENGINE_CALLBACK(FlashWindow)
KINETRA_LUA_ENGINE_INT(GetClientVersion)
KINETRA_LUA_ENGINE_BOOL(IsActiveApp)
KINETRA_LUA_ENGINE_CALLBACK(DisconnectInternal)
KINETRA_LUA_ENGINE_INT(GetInstancesRunningCount)
static int Lua_Client_SetRichPresenceConnect(lua_State* L)
{
	if (!engine) return 0;
	const char* pszOverride = nullptr;
	if (!lua_isnil(L, 1)) pszOverride = luaL_checkstring(L, 1);
	engine->SetRichPresenceConnect(pszOverride);
	return 0;
}

// "CHudDeathNotice" @hud_deathnotice.cpp
static int Lua_Client_PurgeDeathNotices(lua_State* L) {
	CHudElement* pElem = gHUD.FindElement("CHudDeathNotice");
	if (pElem) pElem->Init();
	return 0;
}
static int Lua_Client_AddDeathNotice(lua_State* L) {
	const int attackerId = luaL_checkint(L, 1);
	const int victimId = luaL_checkint(L, 2);
	const char* pszWeapon = luaL_optstring(L, 3, "crowbar");
	CHudElement* pElem = gHUD.FindElement("CHudDeathNotice");
	IGameEventListener2* pListener = dynamic_cast<IGameEventListener2*>(pElem);
	if (pListener && gameeventmanager) {
		IGameEvent* pEvent = gameeventmanager->CreateEvent("player_death", true);
		if (pEvent) {
			pEvent->SetInt("attacker", attackerId);
			pEvent->SetInt("userid", victimId);
			pEvent->SetString("weapon", pszWeapon);
			pListener->FireGameEvent(pEvent);
			gameeventmanager->FreeEvent(pEvent);
		}
	}
	return 0;
}
static int Lua_Client_DisableDeathNotice(lua_State* L)
{
	CHudElement* pElem = gHUD.FindElement("CHudDeathNotice");
	if (pElem)
	{
		pElem->SetActive(false);
		gHUD.RemoveHudElement(pElem);
		lua_pushboolean(L, 1);
		return 1;
	}
	lua_pushboolean(L, 0);
	return 1;
}

// @cam_thirdperson.cpp
static int Lua_Client_GetFinalCameraOffset(lua_State* L)
{
	Vector vec = g_ThirdPersonManager.GetFinalCameraOffset();
	lua_pushnumber(L, vec.x);
	lua_pushnumber(L, vec.y);
	lua_pushnumber(L, vec.z);
	return 3;
}
static int Lua_Client_GetDistanceFraction(lua_State* L)
{
	Vector vec = g_ThirdPersonManager.GetDistanceFraction();
	lua_pushnumber(L, vec.x);
	lua_pushnumber(L, vec.y);
	lua_pushnumber(L, vec.z);
	return 3;
}
static int Lua_Client_SetThirdPerson(lua_State* L)
{
	if (lua_toboolean(L, 1))
		input->CAM_ToThirdPerson();
	else
		input->CAM_ToFirstPerson();
	return 0;
}

static void RegisterClientLuaExports( CKinetraLuaState &lua )
{
	KinetraImGui().ClearLuaCallbacks();

	lua.RegisterKinetraFunction("Echo", Lua_Client_Echo );
	lua.RegisterKinetraFunction("CenterPrint", Lua_Client_CenterPrint);
	lua.RegisterKinetraFunction("ChatPrint", Lua_Client_ChatPrint );
	lua.RegisterKinetraFunction("GetLocalPlayerName", Lua_Client_GetLocalPlayerName );
	lua.RegisterKinetraFunction("SetHudElementActive", Lua_Client_SetHudElementActive);

	// "IVEngineClient013" @cdll_int.h
	lua.RegisterKinetraFunction("GetIntersectingSurfaces", Lua_Client_GetIntersectingSurfaces);
	lua.RegisterKinetraFunction("GetLightForPoint", Lua_Client_GetLightForPoint);
	lua.RegisterKinetraFunction("TraceLineMaterialAndLighting", Lua_Client_TraceLineMaterialAndLighting);
	lua.RegisterKinetraFunction("ParseFile", Lua_Client_ParseFile);
	lua.RegisterKinetraFunction("CopyLocalFile", Lua_Client_CopyLocalFile);
	lua.RegisterKinetraFunction("GetScreenSize", Lua_Client_GetScreenSize);
	lua.RegisterKinetraFunction("ServerCmd", Lua_Client_ServerCmd);
	lua.RegisterKinetraFunction("ClientCmd", Lua_Client_ClientCmd);
	lua.RegisterKinetraFunction("GetPlayerInfo", Lua_Client_GetPlayerInfo);
	lua.RegisterKinetraFunction("GetPlayerForUserID", Lua_Client_GetPlayerForUserID);
	lua.RegisterKinetraFunction("TextMessageGet", Lua_Client_TextMessageGet);
	lua.RegisterKinetraFunction("Con_IsVisible", Lua_Client_Con_IsVisible);
	lua.RegisterKinetraFunction("GetLocalPlayer", Lua_Client_GetLocalPlayer);
	lua.RegisterKinetraFunction("LoadModel", Lua_Client_LoadModel);
	lua.RegisterKinetraFunction("Time", Lua_Client_Time);
	lua.RegisterKinetraFunction("GetLastTimeStamp", Lua_Client_GetLastTimeStamp);
	lua.RegisterKinetraFunction("GetSentence", Lua_Client_GetSentence);
	lua.RegisterKinetraFunction("GetSentenceLength", Lua_Client_GetSentenceLength);
	lua.RegisterKinetraFunction("IsStreaming", Lua_Client_IsStreaming);
	lua.RegisterKinetraFunction("GetViewAngles", Lua_Client_GetViewAngles);
	lua.RegisterKinetraFunction("SetViewAngles", Lua_Client_SetViewAngles);
	lua.RegisterKinetraFunction("GetMaxClients", Lua_Client_GetMaxClients);
	lua.RegisterKinetraFunction("Key_LookupBinding", Lua_Client_Key_LookupBinding);
	lua.RegisterKinetraFunction("Key_BindingForKey", Lua_Client_Key_BindingForKey);
	lua.RegisterKinetraFunction("StartKeyTrapMode", Lua_Client_StartKeyTrapMode);
	lua.RegisterKinetraFunction("CheckDoneKeyTrapping", Lua_Client_CheckDoneKeyTrapping);
	lua.RegisterKinetraFunction("IsInGame", Lua_Client_IsInGame);
	lua.RegisterKinetraFunction("IsConnected", Lua_Client_IsConnected);
	lua.RegisterKinetraFunction("IsDrawingLoadingImage", Lua_Client_IsDrawingLoadingImage);
	lua.RegisterKinetraFunction("Con_NPrintf", Lua_Client_Con_NPrintf);
	lua.RegisterKinetraFunction("Con_NXPrintf", Lua_Client_Con_NXPrintf);
	lua.RegisterKinetraFunction("IsBoxVisible", Lua_Client_IsBoxVisible);
	lua.RegisterKinetraFunction("IsBoxInViewCluster", Lua_Client_IsBoxInViewCluster);
	lua.RegisterKinetraFunction("CullBox", Lua_Client_CullBox);
	lua.RegisterKinetraFunction("Sound_ExtraUpdate", Lua_Client_Sound_ExtraUpdate);
	lua.RegisterKinetraFunction("GetGameDirectory", Lua_Client_GetGameDirectory);
	lua.RegisterKinetraFunction("WorldToScreenMatrix", Lua_Client_WorldToScreenMatrix);
	lua.RegisterKinetraFunction("WorldToViewMatrix", Lua_Client_WorldToViewMatrix);
	lua.RegisterKinetraFunction("GameLumpVersion", Lua_Client_GameLumpVersion);
	lua.RegisterKinetraFunction("GameLumpSize", Lua_Client_GameLumpSize);
	lua.RegisterKinetraFunction("LoadGameLump", Lua_Client_LoadGameLump);
	lua.RegisterKinetraFunction("LevelLeafCount", Lua_Client_LevelLeafCount);
	lua.RegisterKinetraFunction("GetBSPTreeQuery", Lua_Client_GetBSPTreeQuery);
	lua.RegisterKinetraFunction("LinearToGamma", Lua_Client_LinearToGamma);
	lua.RegisterKinetraFunction("LightStyleValue", Lua_Client_LightStyleValue);
	lua.RegisterKinetraFunction("ComputeDynamicLighting", Lua_Client_ComputeDynamicLighting);
	lua.RegisterKinetraFunction("GetAmbientLightColor", Lua_Client_GetAmbientLightColor);
	lua.RegisterKinetraFunction("GetDXSupportLevel", Lua_Client_GetDXSupportLevel);
	lua.RegisterKinetraFunction("SupportsHDR", Lua_Client_SupportsHDR);
	lua.RegisterKinetraFunction("Mat_Stub", Lua_Client_Mat_Stub);
	lua.RegisterKinetraFunction("GetChapterName", Lua_Client_GetChapterName);
	lua.RegisterKinetraFunction("GetLevelName", Lua_Client_GetLevelName);
	lua.RegisterKinetraFunction("GetLevelVersion", Lua_Client_GetLevelVersion);
#if !defined( NO_VOICE )
	lua.RegisterKinetraFunction("GetVoiceTweakAPI", Lua_Client_GetVoiceTweakAPI);
#endif
	lua.RegisterKinetraFunction("EngineStats_BeginFrame", Lua_Client_EngineStats_BeginFrame);
	lua.RegisterKinetraFunction("EngineStats_EndFrame", Lua_Client_EngineStats_EndFrame);
	lua.RegisterKinetraFunction("FireEvents", Lua_Client_FireEvents);
	lua.RegisterKinetraFunction("GetLeavesArea", Lua_Client_GetLeavesArea);
	lua.RegisterKinetraFunction("DoesBoxTouchAreaFrustum", Lua_Client_DoesBoxTouchAreaFrustum);
	lua.RegisterKinetraFunction("SetAudioState", Lua_Client_SetAudioState);
	lua.RegisterKinetraFunction("SentenceGroupPick", Lua_Client_SentenceGroupPick);
	lua.RegisterKinetraFunction("SentenceGroupPickSequential", Lua_Client_SentenceGroupPickSequential);
	lua.RegisterKinetraFunction("SentenceIndexFromName", Lua_Client_SentenceIndexFromName);
	lua.RegisterKinetraFunction("SentenceNameFromIndex", Lua_Client_SentenceNameFromIndex);
	lua.RegisterKinetraFunction("SentenceGroupIndexFromName", Lua_Client_SentenceGroupIndexFromName);
	lua.RegisterKinetraFunction("SentenceGroupNameFromIndex", Lua_Client_SentenceGroupNameFromIndex);
	lua.RegisterKinetraFunction("SentenceLength", Lua_Client_SentenceLength);
	lua.RegisterKinetraFunction("ComputeLighting", Lua_Client_ComputeLighting);
	lua.RegisterKinetraFunction("ActivateOccluder", Lua_Client_ActivateOccluder);
	lua.RegisterKinetraFunction("IsOccluded", Lua_Client_IsOccluded);
	lua.RegisterKinetraFunction("SaveAllocMemory", Lua_Client_SaveAllocMemory);
	lua.RegisterKinetraFunction("SaveFreeMemory", Lua_Client_SaveFreeMemory);
	lua.RegisterKinetraFunction("GetNetChannelInfo", Lua_Client_GetNetChannelInfo);
	lua.RegisterKinetraFunction("DebugDrawPhysCollide", Lua_Client_DebugDrawPhysCollide);
	lua.RegisterKinetraFunction("CheckPoint", Lua_Client_CheckPoint);
	lua.RegisterKinetraFunction("DrawPortals", Lua_Client_DrawPortals);
	lua.RegisterKinetraFunction("IsPlayingDemo", Lua_Client_IsPlayingDemo);
	lua.RegisterKinetraFunction("IsRecordingDemo", Lua_Client_IsRecordingDemo);
	lua.RegisterKinetraFunction("IsPlayingTimeDemo", Lua_Client_IsPlayingTimeDemo);
	lua.RegisterKinetraFunction("GetDemoRecordingTick", Lua_Client_GetDemoRecordingTick);
	lua.RegisterKinetraFunction("GetDemoPlaybackTick", Lua_Client_GetDemoPlaybackTick);
	lua.RegisterKinetraFunction("GetDemoPlaybackStartTick", Lua_Client_GetDemoPlaybackStartTick);
	lua.RegisterKinetraFunction("GetDemoPlaybackTotalTicks", Lua_Client_GetDemoPlaybackTotalTicks);
	lua.RegisterKinetraFunction("IsPaused", Lua_Client_IsPaused);
	lua.RegisterKinetraFunction("IsTakingScreenshot", Lua_Client_IsTakingScreenshot);
	lua.RegisterKinetraFunction("IsHLTV", Lua_Client_IsHLTV);
	lua.RegisterKinetraFunction("IsLevelMainMenuBackground", Lua_Client_IsLevelMainMenuBackground);
	lua.RegisterKinetraFunction("IsInEditMode", Lua_Client_IsInEditMode);
	lua.RegisterKinetraFunction("IsHammerRunning", Lua_Client_IsHammerRunning);
	lua.RegisterKinetraFunction("ExecuteClientCmd", Lua_Client_ExecuteClientCmd);
	lua.RegisterKinetraFunction("MapHasHDRLighting", Lua_Client_MapHasHDRLighting);
	lua.RegisterKinetraFunction("GetAppID", Lua_Client_GetAppID);
	lua.RegisterKinetraFunction("IsLowViolence", Lua_Client_IsLowViolence);
	lua.RegisterKinetraFunction("IsSaveInProgress", Lua_Client_IsSaveInProgress);
	lua.RegisterKinetraFunction("IsSkippingPlayback", Lua_Client_IsSkippingPlayback);
	lua.RegisterKinetraFunction("IsLoadingDemo", Lua_Client_IsLoadingDemo);
	lua.RegisterKinetraFunction("IsPlayingDemoALocallyRecordedDemo", Lua_Client_IsPlayingDemoALocallyRecordedDemo);
	lua.RegisterKinetraFunction("GetDemoPlaybackTimeScale", Lua_Client_GetDemoPlaybackTimeScale);
	lua.RegisterKinetraFunction("GetMainMenuBackgroundName", Lua_Client_GetMainMenuBackgroundName);
	lua.RegisterKinetraFunction("GetVideoModes", Lua_Client_GetVideoModes);
	lua.RegisterKinetraFunction("SetOcclusionParameters", Lua_Client_SetOcclusionParameters);
	lua.RegisterKinetraFunction("GetUILanguage", Lua_Client_GetUILanguage);
	lua.RegisterKinetraFunction("IsSkyboxVisibleFromPoint", Lua_Client_IsSkyboxVisibleFromPoint);
	lua.RegisterKinetraFunction("GetMapEntitiesString", Lua_Client_GetMapEntitiesString);
	lua.RegisterKinetraFunction("GetScreenAspectRatio", Lua_Client_GetScreenAspectRatio);
	lua.RegisterKinetraFunction("REMOVED_SteamRefreshLogin", Lua_Client_REMOVED_SteamRefreshLogin);
	lua.RegisterKinetraFunction("REMOVED_SteamProcessCall", Lua_Client_REMOVED_SteamProcessCall);
	lua.RegisterKinetraFunction("GetEngineBuildNumber", Lua_Client_GetEngineBuildNumber);
	lua.RegisterKinetraFunction("GetProductVersionString", Lua_Client_GetProductVersionString);
	lua.RegisterKinetraFunction("GrabPreColorCorrectedFrame", Lua_Client_GrabPreColorCorrectedFrame);
	lua.RegisterKinetraFunction("GetLightForPointFast", Lua_Client_GetLightForPointFast);
	lua.RegisterKinetraFunction("ClientCmd_Unrestricted", Lua_Client_ClientCmd_Unrestricted);
	lua.RegisterKinetraFunction("SetRestrictServerCommands", Lua_Client_SetRestrictServerCommands);
	lua.RegisterKinetraFunction("SetRestrictClientCommands", Lua_Client_SetRestrictClientCommands);
	lua.RegisterKinetraFunction("SetOverlayBindProxy", Lua_Client_SetOverlayBindProxy);
	lua.RegisterKinetraFunction("CopyFrameBufferToMaterial", Lua_Client_CopyFrameBufferToMaterial);
	lua.RegisterKinetraFunction("ChangeTeam", Lua_Client_ChangeTeam);
	lua.RegisterKinetraFunction("ReadConfiguration", Lua_Client_ReadConfiguration);
	lua.RegisterKinetraFunction("SetAchievementMgr", Lua_Client_SetAchievementMgr);
	lua.RegisterKinetraFunction("GetAchievementMgr", Lua_Client_GetAchievementMgr);
	lua.RegisterKinetraFunction("MapLoadFailed", Lua_Client_MapLoadFailed);
	lua.RegisterKinetraFunction("SetMapLoadFailed", Lua_Client_SetMapLoadFailed);
	lua.RegisterKinetraFunction("IsLowViolence", Lua_Client_IsLowViolence);
	lua.RegisterKinetraFunction("GetMostRecentSaveGame", Lua_Client_GetMostRecentSaveGame);
	lua.RegisterKinetraFunction("SetMostRecentSaveGame", Lua_Client_SetMostRecentSaveGame);
	lua.RegisterKinetraFunction("StartXboxExitingProcess", Lua_Client_StartXboxExitingProcess);
	lua.RegisterKinetraFunction("IsSaveInProgress", Lua_Client_IsSaveInProgress);
	lua.RegisterKinetraFunction("OnStorageDeviceAttached", Lua_Client_OnStorageDeviceAttached);
	lua.RegisterKinetraFunction("OnStorageDeviceDetached", Lua_Client_OnStorageDeviceDetached);
	lua.RegisterKinetraFunction("ResetDemoInterpolation", Lua_Client_ResetDemoInterpolation);
	lua.RegisterKinetraFunction("SetGamestatsData", Lua_Client_SetGamestatsData);
	lua.RegisterKinetraFunction("GetGamestatsData", Lua_Client_GetGamestatsData);
#if defined( USE_SDL )
	lua.RegisterKinetraFunction("GetMouseDelta", Lua_Client_GetMouseDelta);
#endif
	lua.RegisterKinetraFunction("ServerCmdKeyValues", Lua_Client_ServerCmdKeyValues);
	lua.RegisterKinetraFunction("IsSkippingPlayback", Lua_Client_IsSkippingPlayback);
	lua.RegisterKinetraFunction("IsLoadingDemo", Lua_Client_IsLoadingDemo);
	lua.RegisterKinetraFunction("IsPlayingDemoALocallyRecordedDemo", Lua_Client_IsPlayingDemoALocallyRecordedDemo);
	lua.RegisterKinetraFunction("Key_LookupBindingExact", Lua_Client_Key_LookupBindingExact);
	lua.RegisterKinetraFunction("AddPhonemeFile", Lua_Client_AddPhonemeFile);
	lua.RegisterKinetraFunction("GetPausedExpireTime", Lua_Client_GetPausedExpireTime);
	lua.RegisterKinetraFunction("StartDemoRecording", Lua_Client_StartDemoRecording);
	lua.RegisterKinetraFunction("StopDemoRecording", Lua_Client_StopDemoRecording);
	lua.RegisterKinetraFunction("TakeScreenshot", Lua_Client_TakeScreenshot);

	// "IVEngineClient" @cdll_int.h
	lua.RegisterKinetraFunction("GetProtocolVersion", Lua_Client_GetProtocolVersion);
	lua.RegisterKinetraFunction("IsWindowedMode", Lua_Client_IsWindowedMode);
	lua.RegisterKinetraFunction("FlashWindow", Lua_Client_FlashWindow);
	lua.RegisterKinetraFunction("GetClientVersion", Lua_Client_GetClientVersion);
	lua.RegisterKinetraFunction("IsActiveApp", Lua_Client_IsActiveApp);
	lua.RegisterKinetraFunction("DisconnectInternal", Lua_Client_DisconnectInternal);
	lua.RegisterKinetraFunction("GetInstancesRunningCount", Lua_Client_GetInstancesRunningCount);
	lua.RegisterKinetraFunction("SetRichPresenceConnect", Lua_Client_SetRichPresenceConnect);

	// "CHudDeathNotice" @hud_deathnotice.cpp
	lua.RegisterKinetraFunction("PurgeDeathNotices", Lua_Client_PurgeDeathNotices);
	lua.RegisterKinetraFunction("AddDeathNotice", Lua_Client_AddDeathNotice);
	lua.RegisterKinetraFunction("DisableDeathNotice", Lua_Client_DisableDeathNotice);

	// @cam_thirdperson.cpp
	lua.RegisterKinetraFunction("GetFinalCameraOffset", Lua_Client_GetFinalCameraOffset);
	lua.RegisterKinetraFunction("GetDistanceFraction", Lua_Client_GetDistanceFraction);
	lua.RegisterKinetraFunction("SetThirdPerson", Lua_Client_SetThirdPerson);

	KinetraDiscord().RegisterLuaBindings( lua );
	KinetraImGui().RegisterLuaBindings( lua );
}

//-----------------------------------------------------------------------------
// CKinetraLuaClientSystem implementation
//-----------------------------------------------------------------------------

CKinetraLuaClientSystem::CKinetraLuaClientSystem()
	: CAutoGameSystemPerFrame( "CKinetraLuaClientSystem" )
{
}

bool CKinetraLuaClientSystem::Init()
{
	KinetraImGui().Init();
	m_ModManager.Init( KINETRA_REALM_CLIENT, RegisterClientLuaExports );
	m_ModManager.ReloadMods( "client startup" );
	return true;
}

void CKinetraLuaClientSystem::Shutdown()
{
	KinetraImGui().Shutdown();
	KinetraDiscord().Shutdown();
	m_ModManager.Shutdown();
}

void CKinetraLuaClientSystem::Update( float frametime )
{
	if ( cl_lua_autoreload.GetBool() )
	{
		m_ModManager.CheckForHotReload( Plat_FloatTime() );
	}

	KinetraDiscord().RunCallbacks();
	KinetraImGui().RenderMainThreadFrame();
}

int CKinetraLuaClientSystem::ReloadMods( const char *pszReason )
{
	return m_ModManager.ReloadMods( pszReason );
}

//-----------------------------------------------------------------------------
// Client Console Commands
//-----------------------------------------------------------------------------

CON_COMMAND( cl_lua_reload, "Reloads all Kinetra Lua mods on the client." )
{
	const int nCount = g_KinetraLuaClientSystem.ReloadMods( "console cl_lua_reload" );
	Msg( "[Kinetra/Client] Reloaded %d mod(s).\n", nCount );
}

CON_COMMAND( kinetra_reload_mods, "Reloads Kinetra Lua mods on client (and server if connected)." )
{
	const int nCount = g_KinetraLuaClientSystem.ReloadMods( "console kinetra_reload_mods" );
	Msg( "[Kinetra/Client] Reloaded %d mod(s).\n", nCount );

	if ( engine && engine->IsConnected() )
	{
		engine->ServerCmd( "sv_lua_reload" );
	}
}

CON_COMMAND( cl_lua_run, "Executes a Lua snippet in the client LuaJIT state." )
{
	if ( args.ArgC() < 2 )
	{
		Msg( "Usage: cl_lua_run <lua code>\n" );
		return;
	}

	g_KinetraLuaClientSystem.GetModManager().GetLuaState().ExecuteString( args.ArgS(), "cl_lua_run" );
}

CON_COMMAND( cl_lua_status, "Prints loaded Kinetra Lua mods on the client." )
{
	const CUtlVector<KinetraModEntry_t *> &mods = g_KinetraLuaClientSystem.GetModManager().GetLoadedMods();
	Msg( "[Kinetra/Client] %d mod(s) loaded:\n", mods.Count() );
	for ( int i = 0; i < mods.Count(); ++i )
	{
		Msg( "  %d. %s (%s)\n", i + 1, mods[i]->name.Get(), mods[i]->bIsDirectory ? "folder" : "file" );
	}
}
