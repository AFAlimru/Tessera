// The mobs converted: which Bedrock entity file, geometry and texture keys the Java files go to.
// name, entity file, "geometry key=.jem" (the first one's motion is used), "texture key=file
// under textures/entity/", material for all (empty: the entity's own), baby.
// clang-format off
constexpr Mob kMobs[] = {
    {"cow", "cow", "default=cow,cold=cold_cow,warm=warm_cow", "default=cow/temperate_cow,cold=cow/cold_cow,warm=cow/warm_cow", "entity_alphatest", parts(8, 6)},
    {"pig", "pig", "default=pig", "default=pig/temperate_pig,cold=pig/cold_pig,warm=pig/warm_pig", "entity_alphatest", parts(4, 4), "saddle|pig_saddle|equipment/pig_saddle/saddle|q.is_saddled"},
    {"sheep", "sheep", "default=sheep,sheared=sheep", "", "", parts(8, 4)},
    {"chicken", "chicken", "default=chicken,warm=chicken,cold=cold_chicken", "default=chicken/temperate_chicken,warm=chicken/warm_chicken,cold=chicken/cold_chicken", "entity_alphatest", parts(5, 2)},
    {"horse", "horse_v3", "default=horse", "base_white=horse/horse_white,base_creamy=horse/horse_creamy,base_chestnut=horse/horse_chestnut,base_brown=horse/horse_brown,base_black=horse/horse_black,base_gray=horse/horse_gray,base_darkbrown=horse/horse_darkbrown", "", kHorse, "saddle|horse_saddle|equipment/horse_saddle/saddle|q.is_saddled"},
    {"donkey", "donkey_v3", "default=donkey", "donkey=horse/donkey", "", kHorse, "saddle|donkey_saddle|equipment/donkey_saddle/saddle|q.is_saddled"},
    {"mule", "mule_v3", "default=mule", "mule=horse/mule", "", kHorse, "saddle|mule_saddle|equipment/mule_saddle/saddle|q.is_saddled"},
    {"skeleton_horse", "skeleton_horse_v3", "default=skeleton_horse", "skeleton=horse/horse_skeleton", "", kHorse},
    {"zombie_horse", "zombie_horse_v3", "default=zombie_horse", "zombie=horse/horse_zombie", "", kHorse, "saddle|zombie_horse_saddle|equipment/zombie_horse_saddle/saddle|q.is_saddled"},
    {"wolf", "wolf", "default=wolf", "@wolf", "", parts(5, 2)},
    {"cat", "cat", "default=cat", "white=cat/white,black=cat/black,red=cat/red,siamese=cat/siamese,british=cat/british_shorthair,calico=cat/calico,persian=cat/persian,ragdoll=cat/ragdoll,tabby=cat/tabby,jellie=cat/jellie,all_black=cat/all_black", "", parts(10, 4, .75), "", .8},
    {"fox", "fox", "default=fox", "red=fox/fox,arctic=fox/snow_fox", "", parts(8, 3.35, .75)},
    {"goat", "goat", "default=goat", "default=goat/goat", "", parts(19, 1, .6)},
    {"bee", "bee", "default=bee", "default=bee/bee,angry=bee/bee_angry,nectar=bee/bee_nectar,angry_nectar=bee/bee_angry_nectar", "", whole(.5)},
    {"bat", "bat", "default=bat", "default=bat", ""},
    {"parrot", "parrot", "default=parrot", "blue=parrot/parrot_blue,green=parrot/parrot_green,red_blue=parrot/parrot_red_blue,yellow_blue=parrot/parrot_yellow_blue,grey=parrot/parrot_grey", ""},
    {"allay", "allay", "default=allay", "default=allay/allay", ""},
    {"axolotl", "axolotl", "default=axolotl", "blue=axolotl/axolotl_blue,cyan=axolotl/axolotl_cyan,gold=axolotl/axolotl_gold,lucy=axolotl/axolotl_lucy,wild=axolotl/axolotl_wild", "", whole(.5)},
    {"frog", "frog", "default=frog", "temperate=frog/temperate_frog,cold=frog/cold_frog,warm=frog/warm_frog", ""},
    {"turtle", "turtle", "default=turtle", "default=turtle/big_sea_turtle", "", {Baby::Parts, 1.0 / 6, 120, 1.0 / 6, 120, 0}},
    {"dolphin", "dolphin", "default=dolphin", "default=dolphin", "", whole(.5)},
    {"squid", "squid", "default=squid", "default=squid/squid", "", whole(.5)},
    {"glow_squid", "glow_squid", "default=glow_squid", "default=squid/glow_squid", "", whole(.5)},
    {"villager", "villager_v2", "default=villager", "base=villager/villager,base2=villager/villager,base3=villager/villager,base4=villager/villager,base5=villager/villager,base6=villager/villager", "", whole(.5)},
    {"wandering_trader", "wandering_trader", "default=wandering_trader", "default=wandering_trader", ""},
    {"witch", "witch", "default=witch", "default=witch", ""},
    {"vindicator", "vindicator", "default=vindicator", "default=illager/vindicator", ""},
    {"pillager", "pillager", "default=pillager", "default=illager/pillager", ""},
    {"evoker", "evocation_illager", "default=evoker", "default=illager/evoker", ""},
    {"ravager", "ravager", "default=ravager", "default=illager/ravager", ""},
    {"vex", "vex", "default=vex", "default=illager/vex,charging=illager/vex_charging", ""},
    {"iron_golem", "iron_golem", "default=iron_golem", "default=iron_golem/iron_golem", ""},
    {"creeper", "creeper", "default=creeper", "default=creeper/creeper", ""},
    {"spider", "spider", "default=spider", "default=spider/spider", ""},
    {"cave_spider", "cave_spider", "default=cave_spider", "default=spider/cave_spider", ""},
    {"zombie", "zombie", "default=zombie", "default=zombie/zombie", "", kHumanoid},
    {"husk", "husk", "default=husk", "default=zombie/husk", "", kHumanoid},
    {"drowned", "drowned", "default=drowned", "default=zombie/drowned", "", kHumanoid},
    {"zombie_villager", "zombie_villager_v2", "default=zombie_villager", "default=zombie_villager/zombie_villager", "", kHumanoid},
    {"skeleton", "skeleton", "default=skeleton", "default=skeleton/skeleton", ""},
    {"stray", "stray", "default=stray,overlay=stray_outer", "default=skeleton/stray,overlay=skeleton/stray_overlay", ""},
    {"wither_skeleton", "wither_skeleton", "default=wither_skeleton", "default=skeleton/wither_skeleton", ""},
    {"enderman", "enderman", "default=enderman", "default=enderman/enderman", ""},
    {"endermite", "endermite", "default=endermite", "default=endermite", ""},
    {"phantom", "phantom", "default=phantom", "", ""},
    {"blaze", "blaze", "default=blaze", "default=blaze", ""},
    {"ghast", "ghast", "default=ghast", "", ""},
    {"piglin", "piglin", "default=piglin", "default=piglin/piglin", "", kHumanoid},
    {"zombie_pigman", "zombie_pigman", "default=zombified_piglin", "default=piglin/zombified_piglin", "", kHumanoid},
    {"hoglin", "hoglin", "default=hoglin", "default=hoglin/hoglin", "", parts(8, 6, 1.5 / 1.9)},
    {"zoglin", "zoglin", "default=zoglin", "default=hoglin/zoglin", "", parts(8, 6, 1.5 / 1.9)},
};

// Pictures only the babies of 26.1 have a place for, as above.
constexpr char const* kBabyTextures[][2] = {{"fox", "sleep_red=fox/fox_sleep,sleep_arctic=fox/fox_snow_sleep"}};

// What Java's own animation gives parts that packs' maths read (it runs before theirs).
struct Own {
    char const* jem; // " cow pig "
    char const* target;
    char const* maths;
};
constexpr Own kOwn[] = {
    {" fox ", "body.rx", "if(is_sitting, pi/6, pi/2)"},
    {" fox ", "body.ty", "if(is_child, if(is_sitting, 16.5, 20), if(is_sitting, 9, 16))"},
    {" fox ", "body.tz", "if(is_sitting, -3, -6)*if(is_child, 0.5, 1)"},
    {" skeleton stray wither_skeleton ", "left_arm.ry", "if(is_aggressive, 0.5, 0)"},
    {" skeleton stray wither_skeleton ", "right_arm.ry", "if(is_aggressive, -0.1, 0)"},
    {" hoglin zoglin ", "head.rx", "0.87266"},
    {" goat ", "head.rx", "torad(head_pitch)"},
    {" evoker ", "right_arm.visible", "is_casting"},
    {" squid glow_squid ", "tentacle1.rx", "max(0, sin(age/5 -sin(age/5)/2)*30+15)/45*0.785"},
    {" zombie husk drowned zombie_villager ", "right_arm.rx", "if(is_aggressive, -2.09, -1.4)"},
    {" zombie husk drowned zombie_villager ", "left_arm.rx", "if(is_aggressive, -2.09, -1.4)"},
    {" sheep ", "var.tessera_eat", "clamp(var.tessera_eat +if(tessera_grazing, 5, -5)*frame_time, 0, 1)"},
    {" sheep ", "head.ty", "if(is_child, 14, 6) +var.tessera_eat*if(is_child, 4.5, 9)"},
    {" sheep ", "head.rx", "if(var.tessera_eat>0, pi/5 +0.21991149*sin(age*0.9), torad(head_pitch))"},
    {" horse donkey mule skeleton_horse zombie_horse ", "body.rx", "-pi/4*tessera_stand"},
    {" horse donkey mule skeleton_horse zombie_horse ", "neck.ty", "if(is_child, 11.110297, 4) +lerp(tessera_eat, lerp(tessera_stand, 0, -8), 7)*if(is_child, 0.5, 1)"},
    {" horse donkey mule skeleton_horse zombie_horse ", "var.tessera_look", "head_pitch*0.017453292 +if(limb_speed>0.2, cos(limb_swing*0.8)*0.15*limb_speed, 0)"},
    {" horse donkey mule skeleton_horse zombie_horse ", "neck.rx", "tessera_stand*(pi/12 +var.tessera_look) +tessera_eat*(2.1816616 +sin(age)*0.05) +(1-max(tessera_stand, tessera_eat))*(0.5235988 +var.tessera_look)"},
    {" horse donkey mule skeleton_horse zombie_horse ", "tail.ry", "if(tessera_tail, cos(age*0.7), 0)"},
    {" turtle ", "root.ty", "if(is_child, 2, 0)"}, // its small body ends above the ground otherwise
    {" donkey mule ", "left_chest.visible", "tessera_chested"},
    {" donkey mule ", "right_chest.visible", "tessera_chested"},
};
// The same for the babies Java has had since 26.1, whose models are their own: in place of the above.
constexpr Own kOwnBaby[] = {
    {" fox ", "body.rx", "if(is_sitting, torad(-50), 0)"},
    {" fox ", "body.ty", "if(is_sitting, 21.4, 20)"},
    {" fox ", "body.tz", "if(is_sitting, -0.26, 2)"},
    {" goat ", "head.rx", "torad(22.5)"},
    {" horse skeleton_horse zombie_horse ", "neck.ty", "lerp(tessera_eat, lerp(tessera_stand, 10, 8), 17)"},
    {" donkey mule ", "neck.rx", "torad(95)*tessera_eat -torad(15)*tessera_stand"},
    {" turtle ", "root.ty", "0"},
    {" squid glow_squid ", "root.ty", "7"}, // Java draws it lower than its model says, Bedrock's baby is there
};
// Java's motion of the common parts, for the ones a pack draws but does not move.
constexpr Own kUsual[] = {
    {"", "head.rx", "torad(head_pitch)"},
    {"", "head.ry", "torad(head_yaw)"},
    {"", "leg1.rx", "cos(limb_swing*0.6662)*1.4*limb_speed"},
    {"", "leg2.rx", "cos(limb_swing*0.6662 +pi)*1.4*limb_speed"},
    {"", "leg3.rx", "cos(limb_swing*0.6662 +pi)*1.4*limb_speed"},
    {"", "leg4.rx", "cos(limb_swing*0.6662)*1.4*limb_speed"},
    {"", "right_leg.rx", "cos(limb_swing*0.6662)*1.4*limb_speed"},
    {"", "left_leg.rx", "cos(limb_swing*0.6662 +pi)*1.4*limb_speed"},
    {"", "right_arm.rx", "cos(limb_swing*0.6662 +pi)*limb_speed"},
    {"", "left_arm.rx", "cos(limb_swing*0.6662)*limb_speed"},
};
// clang-format on
