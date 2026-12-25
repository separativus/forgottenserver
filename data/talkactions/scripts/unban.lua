function onSay(player, words, param)
	if not player:getGroup():getAccess() then
		return true
	end

	local resultId = db.storeQuery("SELECT `account_id`, INET6_NTOA(`lastip`) AS `lastip` FROM `players` WHERE `name` = " .. db.escapeString(param))
	if resultId == false then
		return false
	end

	local accountSuccess = db.query("DELETE FROM `account_bans` WHERE `account_id` = " .. result.getNumber(resultId, "account_id"))
	local ipSuccess = db.query("DELETE FROM `ip_bans` WHERE `ip` = INET6_ATON(" .. db.escapeString(result.getString(resultId, "lastip")) .. ")")
	result.free(resultId)
	if accountSuccess and ipSuccess then
		player:sendTextMessage(MESSAGE_EVENT_ADVANCE, param .. " has been unbanned.")
	else
		player:sendTextMessage(MESSAGE_EVENT_ADVANCE, param .. " could not be unbanned.")
	end
	return false
end
