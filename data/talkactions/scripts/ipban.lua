local ipBanDays = 7

function onSay(player, words, param)
	if not player:getGroup():getAccess() then
		return true
	end

	local resultId = db.storeQuery("SELECT `name` FROM `players` WHERE `name` = " .. db.escapeString(param))
	if resultId == false then
		return false
	end

	local targetName = result.getString(resultId, "name")
	result.free(resultId)

	local targetIp = "0.0.0.0"
	-- the name from the database: it ignores a space after the name, Player() does not
	local targetPlayer = Player(targetName)
	if targetPlayer then
		targetIp = targetPlayer:getIp()
		targetPlayer:remove()
	end

	-- a player without a connection has no address: read the last one, which remove() has just saved
	if targetIp == "0.0.0.0" then
		resultId = db.storeQuery("SELECT INET6_NTOA(`lastip`) AS `lastip` FROM `players` WHERE `name` = " .. db.escapeString(targetName))
		if resultId ~= false then
			targetIp = result.getString(resultId, "lastip")
			result.free(resultId)
		end
	end

	-- empty: the column holds no address, the player never logged in
	if targetIp == "" or targetIp == "0.0.0.0" then
		player:sendTextMessage(MESSAGE_EVENT_ADVANCE, targetName .. "  could not be IP banned: no address is known.")
		return false
	end

	local ipValue = "INET6_ATON(" .. db.escapeString(targetIp) .. ")"

	local timeNow = os.time()

	-- the engine drops a ban that has run out only when its address connects again
	db.query("DELETE FROM `ip_bans` WHERE `ip` = " .. ipValue .. " AND `expires_at` != 0 AND `expires_at` < " .. timeNow)

	resultId = db.storeQuery("SELECT 1 FROM `ip_bans` WHERE `ip` = " .. ipValue)
	if resultId ~= false then
		player:sendTextMessage(MESSAGE_EVENT_ADVANCE, targetName .. "  is already IP banned.")
		result.free(resultId)
		return false
	end

	local success = db.query("INSERT INTO `ip_bans` (`ip`, `reason`, `banned_at`, `expires_at`, `banned_by`) VALUES (" ..
			ipValue .. ", '', " .. timeNow .. ", " .. timeNow + (ipBanDays * 86400) .. ", " .. player:getGuid() .. ")")
	if success then
		player:sendTextMessage(MESSAGE_EVENT_ADVANCE, targetName .. "  has been IP banned.")
	else
		player:sendTextMessage(MESSAGE_EVENT_ADVANCE, targetName .. "  could not be IP banned.")
	end
	return false
end
