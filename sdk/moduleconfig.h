#ifndef __MODULECONFIG_H__
#define __MODULECONFIG_H__

#define MODULE_NAME "AI Navigation Framework"
#define MODULE_VERSION "0.5.1-beta"
#define MODULE_AUTHOR "thezolotoi"
#define MODULE_URL ""
#define MODULE_LOGTAG "AINAV"
#define MODULE_LIBRARY "ainav"
#define MODULE_LIBCLASS ""

#define MODULE_RELOAD_ON_MAPCHANGE 0

#ifdef __DATE__
#define MODULE_DATE __DATE__
#else
#define MODULE_DATE "Unknown"
#endif

#define USE_METAMOD

#define FN_AMXX_ATTACH              OnAmxxAttach
#define FN_AMXX_DETACH              OnAmxxDetach
#define FN_AMXX_PLUGINSLOADED       OnPluginsLoaded
#define FN_META_ATTACH              OnMetaAttach

#define FN_DispatchSpawn            OnDispatchSpawn
#define FN_DispatchSpawn_Post       OnDispatchSpawn_Post
#define FN_ServerActivate_Post      OnServerActivate_Post
#define FN_ServerDeactivate_Post    OnServerDeactivate_Post
#define FN_StartFrame_Post          OnStartFrame_Post
#define FN_ClientDisconnect_Post    OnClientDisconnect_Post
#define FN_ClientCommand            OnClientCommand
#define FN_PlayerPreThink_Post      OnPlayerPreThink_Post
#define FN_DispatchTouch_Post       OnDispatchTouch_Post
#define FN_DispatchKeyValue         OnDispatchKeyValue
#endif // __MODULECONFIG_H__