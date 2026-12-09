-- AzerothCore's 2026_11_19_04.sql gives these creatures their WotLK Classic level
-- ranges. Where this module's files ran before that core update, the core values
-- win; put back the levels this module sets in vanilla_creatures.sql,
-- tbc_creatures.sql and vanilla_world_level_adjustments.sql.

UPDATE `creature_template` SET `minlevel` = 57, `maxlevel` = 57 WHERE `entry` = 4624;  -- Booty Bay Bruiser
UPDATE `creature_template` SET `minlevel` = 60, `maxlevel` = 60 WHERE `entry` = 25889; -- Blade's Edge Flame Warden
UPDATE `creature_template` SET `minlevel` = 55, `maxlevel` = 55 WHERE `entry` = 31431; -- Overlord Runthak
UPDATE `creature_template` SET `minlevel` = 55, `maxlevel` = 55 WHERE `entry` = 32834; -- Knight-Lieutenant Moonstrike
UPDATE `creature_template` SET `minlevel` = 55, `maxlevel` = 55 WHERE `entry` = 37671; -- Crown Supply Guard
UPDATE `creature_template` SET `maxlevel` = 59 WHERE `entry` = 11284; -- Dark Shade
UPDATE `creature_template` SET `minlevel` = 20 WHERE `entry` = 24736; -- Sulan Dunadaire
UPDATE `creature_template` SET `minlevel` = 61 WHERE `entry` = 26222; -- Twilight Cryomancer
UPDATE `creature_template` SET `minlevel` = 62 WHERE `entry` = 26223; -- Twilight Frostblade
UPDATE `creature_template` SET `minlevel` = 53 WHERE `entry` = 28060; -- Nyuni
