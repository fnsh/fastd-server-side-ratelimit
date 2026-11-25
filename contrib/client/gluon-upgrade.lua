#!/usr/bin/lua

local uci = require('simple-uci').cursor()
local platform = require 'gluon.platform'

local limit_enabled = uci:get_bool('gluon', 'mesh_vpn', 'limit_enabled')
local limit_exact = uci:get_bool('gluon', 'mesh_vpn', 'limit_exact')
local configured_downstream = uci:get('gluon', 'mesh_vpn', 'limit_ingress') or 0
local configured_upstream = uci:get('gluon', 'mesh_vpn', 'limit_egress') or 0

if not limit_enabled then
	configured_downstream = 0
	configured_upstream = 0
end

local minimum_downstream = 0
local minimum_upstream = 0
local maximum_downstream = configured_downstream
local maximum_upstream = configured_upstream

if limit_exact then
	minimum_downstream = configured_downstream
	minimum_upstream = configured_upstream
end

-- Need to remove simple-tc and sqm rules
uci:delete('simple-tc', 'mesh_vpn')
uci:delete('sqm', 'mesh_vpn')

-- Reset fssrl rules
uci:delete('fssrl', 'vpn')

-- Add IPv6 LL to mesh-vpn interface
uci:section('network', 'interface', 'mesh_vpn_fssrl', {
	ifname = 'mesh-vpn',
	proto = 'static',
})
uci:set_list('network', 'mesh_vpn_fssrl', 'ip6addr', {'fe80::f421:d:2/64'})

-- Configure own rules
uci:section('fssrl', 'fssrl', 'vpn', {
	enabled = '1',
	interface = 'mesh-vpn',
	minimum_downstream = minimum_downstream,
	minimum_upstream = minimum_upstream,
	maximum_downstream = maximum_downstream,
	maximum_upstream = maximum_upstream,
	script = '/usr/share/fssrl/apply-rate-limit.sh',
	target = platform.get_target(),
	subtarget = platform.get_subtarget(),
	model_name = platform.get_board_name(),
})

-- Check if ratelimiting shall be force-disabled
if uci:get_bool('gluon', 'mesh_vpn', 'fssrl_disabled') then
	uci:set('fssrl', 'vpn', 'disable_shaping', {'local-upstream', 'remote-upstream', 'local-downstream', 'remote-downstream'})
else
	uci:delete('fssrl', 'vpn', 'disable_shaping')
end

uci:save('network')
uci:save('simple-tc')
uci:save('sqm')
uci:save('fssrl')
