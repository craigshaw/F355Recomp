"""Button-only Championship routes from clean cards, including Car Settings."""

CAR_SETTINGS = ("setup", "default", "delete", "overwrite")
SETTINGS_WRITES = {"setup": 1, "round2save": 1, "delete": 2, "overwrite": 2}
ALL_COURSES = ("motegi", "short", "monza", "sugo", "suzuka", "beach")


def car_settings(name):
    # Change car 1 to 2, move to Exit, then left three times to Save on A1.
    taps = {3120: 128, 3180: 128, 3320: 4, 3580: 32, 3640: 4, 3700: 128, 3760: 4}
    taps.update({3840 + i*24: 32 for i in range(9)})
    taps.update({4110: 64, 4140: 64, 4170: 64, 4240: 4, 4520: 4})
    if name == "default":
        # Decline the save, restore defaults, try Delete on an empty card.
        return taps | {4770: 4, 5080: 2, 5400: 8, 5690: 128, 5750: 128, 5810: 4,
                       6050: 64, 6140: 4, 6490: 8}

    taps.update({4720: 64, 4780: 4, 5540: 4, 5840: 2, 6170: 8})
    if name == "delete":
        taps.update({6460: 128, 6580: 4, 6840: 4, 7090: 4, 7330: 64, 7400: 4,
                     8150: 4, 8450: 2, 8750: 8})
    elif name == "overwrite":
        # Change car 2 to 3, then save again in the same slot.
        taps.update({6460 + i*24: 16 for i in range(9)})
        taps.update({6770: 4, 6830: 128, 6890: 4})
        taps.update({6970 + i*24: 32 for i in range(9)})
        taps.update({7230: 64, 7270: 64, 7310: 64, 7400: 4, 7660: 4, 7870: 64, 7950: 4,
                     8650: 4, 8900: 2, 9150: 8})
    return taps


def buttons(name):
    if name in CAR_SETTINGS:
        return car_settings(name)
    if name in ("testquit", "testretire"):
        test = {3110: 128, 3540: 4, 3840: 4}
        if name == "testquit":
            return test | {4830: 8, 4950: 32, 5010: 32, 5100: 4, 5490: 4, 5850: 4}
        return test | {4900: 8, 5050: 32, 5150: 4, 5350: 64, 5450: 4, 5790: 4}

    race = {3200: 4}
    if name == "retire":
        return race | {4760: 8, 4880: 32, 4980: 4, 5190: 64, 5290: 4, 5650: 4, 5980: 4}
    if name == "intermediate":
        return race | {2720: 128, 2800: 32, 4800: 8, 4920: 32, 5020: 4, 5340: 4, 5640: 4, 5940: 4}
    if name in ("round2save", "final"):
        # Retire and advance. The final round leads to name entry.
        period = 1870
        for i in range(1 if name == "round2save" else 6):
            start = 3200 + i*period
            race.update({start: 4, start+800: 8, start+910: 32, start+1010: 4,
                         start+1300: 4, start+1570: 4})
        if name == "round2save":
            return race | {f+period: b for f, b in car_settings("setup").items()}
        race[start+period] = 4
        return race | {14720: 4, 15110: 4, 15550: 4, 16000: 4, 16700: 4}
    raise ValueError(name)


# Full runs also sample the intervening menus. Only the reviewed screens
# below are needed in the quick plans. Both use the same inputs.
FRAMES = {
    "retire": 6930,
    "testretire": 6470,
    "testquit": 6350,
    "intermediate": 6610,
    "default": 6730,
    "delete": 9060,
    "overwrite": 9410,
    "round2save": 8500,
    "final": 17430,
}

IMAGES = {
    "retire": [4830, 4960, 5050, 5160, 5240, 5410, 5620, 5880, 6240, 6560, 6900],
    "testretire": [4250, 4820, 4980, 5120, 5230, 5400, 5590, 5760, 6100, 6430],
    "testquit": [4250, 4900, 5060, 5210, 5400, 5630, 5800, 6010, 6300],
    "intermediate": [2680, 2780, 2870, 3120, 3950, 4600, 4990, 5270, 5550, 5840, 6200, 6550],
    "default": [3550, 3810, 4210, 4700, 4980, 5270, 5610, 5790, 5980, 6100, 6390, 6700],
    "delete": [4210, 4380, 5440, 6380, 6520, 6750, 6990, 7230, 7370, 7510, 7870, 8090, 8370, 8650, 9030],
    "overwrite": [5440, 6380, 6720, 6930, 7200, 7380, 7580, 7820, 7910, 8110, 8390, 8580, 8820, 9060, 9380],
    "round2save": [4440, 4910, 5120, 5420, 5680, 6080, 6250, 6630, 7310, 7910, 8250, 8470],
    "final": [4990, 6860, 8730, 10600, 12470, 13790, 14070, 14340, 14630, 14950, 15330, 15850, 16300, 16650, 17000, 17400],
}

REVIEWED = {
    "retire": {
        4960: "5f6056d0dea499008cbc3d489be3c53f3504bdb0bc8a3d0842394a640795a877",
        5160: "3caae693cfd30360381fc9acdff8afc2db023f3e5d84e8a3c14eacadd105b0ec",
        5880: "8740fc19162e863d7194849363b7cd1af9aedb1a5466152bdc40ba46cb4895bb",
        6240: "10588e9dbfe6a51f6e0d26824dacd995f909433a4bc56689a08b089e4a80ec90",
        6560: "f4177aaaf149e1d64ba0a2ae471aec16a1eb9eb032ed2a5fd4ad13f0c508dd7e",
    },
    "testretire": {
        5120: "1cd8f8b351b064e3264d059b0565ef71c6bbca6387892ec6df21bd3eb35c8962",
        5400: "0f399a05d2510b6635bd84f708b668ff3139fbb3d80a60cc618f95287582c38a",
        6430: "10588e9dbfe6a51f6e0d26824dacd995f909433a4bc56689a08b089e4a80ec90",
    },
    "testquit": {
        5060: "c9f6819e6ae146c3aeab03d6751b7db726fab4c31da07860c7ddb453d2f5cb99",
        5630: "7498dd8320fa76ecffc55bee290a7c7c37be335a5d7937a8e34ebe87f9c23ccf",
        6300: "373d5c7d9a77d1f1b44fb4bf479d52d0d08b089b13b37cc258b05c116ba174f9",
    },
    "intermediate": {
        2870: "407bc27d16cfabca020d9faafc997405110bab5dc59002d93ba9ad296b7ba30c",
        5840: "89cc7702251c0e0dce65cdc690aa3733cc5094db47bea460af75d6d3e895b6b7",
        6550: "76df17fe92481afd9dfed0e3cfe12aec903e898764f09c0dc4a64188a4dbab04",
    },
    "default": {
        4700: "9f18764e50889e8f59956d82195841fffafd68e676928db7c6a6a8709fd8c648",
        5610: "a6051bedf6962395d0b78b3bf7cea19b1175c1a8b5ca193a8c4aa6099d33be93",
        5980: "6f5cf14ce178805c3468dbd5203f3d2c79d4e45f23684cb418b3a235a1d95d82",
        6700: "3b13ca68a75334e0fc7c0801075304d2b0c0ddc197074c2715c760e2677bad0b",
    },
    "delete": {
        5440: "c4a3016095d0cdf16c838de9081666d4944b0b927509e572e8619de9a77c193e",
        6520: "0c9cdae87dce0222839dcde99b23c71bf07d6abb4d6bd725f5a267edf739bb39",
        7230: "69576c52b79e77ebf24c9392b83057494450f5d95b77025e2c956f0400321ad2",
        8090: "e362ff0bf7349bbc6e39e8fd9ec906495ad4e6cc098f84a232dc4745a9784869",
    },
    "overwrite": {
        5440: "c4a3016095d0cdf16c838de9081666d4944b0b927509e572e8619de9a77c193e",
        6930: "3c97d8c973eac3aea7a897bd7294f00dccfe1e0ea35ad9f9661bdea4e8052b36",
        7910: "ce3bae1a91e19f161f3089b5b142575f380dd928176df827ee0941e68931ed59",
        8580: "96b8801b3b72bf32723642ae533f2e817562aeabae82427d273ea29af3f696d6",
    },
    "round2save": {
        4440: "18af02bcff3f68caff1332f513fd6ef215b1ab08c7a907fd3c8b0b0494459c7c",
        4910: "8be0ff77e1dffa64a9e5db2acc0566dddaddcc780581e5bf65d6741ff08f2f9a",
        5680: "6bed8276b4112901e0d4d27a53e82b3c12dd3f75ed2f39bed0a1b4e1907071ce",
        7310: "0e4cb3e8da53c957af4230b37342203e062c4df77092d813f5336c5a41af5b56",
    },
    "final": {
        12470: "9de154159cb7811a0949232a1813e452c3848e0a871a36c857d6012ca0247d11",
        13790: "78277de94ccfa8ebb53c345b4b2f7c82c65afabe1f6c21d16a394a18288b8da5",
        14630: "effb7bced1d08e9a1e565453a80c46d6864d430179962bf1a24fb56d22790120",
        15850: "8885410f85b381ebb50c362ec8ee6a968e39eeaac2e9522cdeee34bbba13801e",
        16300: "f2807abe68a48e475993faa5ee0bb17ccf13e40053e05995e23aab547d8da97a",
        17400: "cd8ed1cdb14508d0d96c876c9afd31c0ae3ea0ebacffb376b47a8fad479925d0",
    },
}
