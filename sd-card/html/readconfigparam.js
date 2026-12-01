var config_gesamt = "";
var config_split = [];
var param = [];
var category;
var ref = new Array(2);
var NUMBERS = new Array(0);
var REFERENCES = new Array(0);

function getNUMBERSList() {
    _domainname = getDomainname(); 
    var namenumberslist = "";

    var xhttp = new XMLHttpRequest();
	
    xhttp.addEventListener('load', function(event) {
        if (xhttp.status >= 200 && xhttp.status < 300) {
            namenumberslist = xhttp.responseText;
        } 
        else {
            console.warn(request.statusText, request.responseText);
        }
    });

    try {
        url = _domainname + '/editflow?task=namenumbers';     
        xhttp.open("GET", url, false);
        xhttp.send();
    } catch (error) {}

    namenumberslist = namenumberslist.split("\t");

    return namenumberslist;
}

function getDATAList() {
    _domainname = getDomainname(); 
    datalist = "";

    var xhttp = new XMLHttpRequest();
	
    xhttp.addEventListener('load', function(event) {
        if (xhttp.status >= 200 && xhttp.status < 300) {
            datalist = xhttp.responseText;
        } 
        else {
            console.warn(request.statusText, request.responseText);
        }
    });

    try {
        url = _domainname + '/editflow?task=data';     
        xhttp.open("GET", url, false);
        xhttp.send();
    } catch (error) {}

    datalist = datalist.split("\t");
    datalist.pop();
    datalist.sort();

    return datalist;
}

function getTFLITEList() {
    _domainname = getDomainname(); 
    tflitelist = "";

    var xhttp = new XMLHttpRequest();
	
    xhttp.addEventListener('load', function(event) {
        if (xhttp.status >= 200 && xhttp.status < 300) {
            tflitelist = xhttp.responseText;
        } 
        else {
            console.warn(request.statusText, request.responseText);
        }
    });

    try {
        url = _domainname + '/editflow?task=tflite';
        xhttp.open("GET", url, false);
        xhttp.send();
    } catch (error) {}

    tflitelist = tflitelist.split("\t");
    tflitelist.sort();

    return tflitelist;
}

function ParseConfig() {
    config_split = config_gesamt.split("\n");
    var aktline = 0;

    // Rebuild parser state from the current config instead of retaining entries
    // from a previous ParseConfig() call.
    NUMBERS = new Array(0);
    REFERENCES = new Array(0);
    param = new Object();
    category = new Object(); 

    var catname = "TakeImage";
    category[catname] = new Object(); 
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "RawImagesLocation");
    ParamAddValue(param, catname, "RawImagesRetention");
    ParamAddValue(param, catname, "WaitBeforeTakingPicture", 1, false, "5");
    ParamAddValue(param, catname, "CamGainceiling", 1, false, "x8");		// Image gain (GAINCEILING_x2, x4, x8, x16, x32, x64 or x128)
    ParamAddValue(param, catname, "CamQuality", 1, false, "10");    		// 0 - 63
    ParamAddValue(param, catname, "CamBrightness", 1, false, "0"); 		// (-2 to 2) - set brightness
    ParamAddValue(param, catname, "CamContrast", 1, false, "0");   		//-2 - 2
    ParamAddValue(param, catname, "CamSaturation", 1, false, "0"); 		//-2 - 2
    ParamAddValue(param, catname, "CamSharpness", 1, false, "0");  		//-2 - 2
    ParamAddValue(param, catname, "CamAutoSharpness", 1, false, "false");  	// (1 or 0)	
    ParamAddValue(param, catname, "CamSpecialEffect", 1, false, "no_effect"); 	// 0 - 6
    ParamAddValue(param, catname, "CamWbMode", 1, false, "auto");        	// 0 to 4 - if awb_gain enabled (0 - Auto, 1 - Sunny, 2 - Cloudy, 3 - Office, 4 - Home)
    ParamAddValue(param, catname, "CamAwb", 1, false, "true");           	// white balance enable (0 or 1)
    ParamAddValue(param, catname, "CamAwbGain", 1, false, "true");       	// Auto White Balance enable (0 or 1)
    ParamAddValue(param, catname, "CamAec", 1, false, "true");           	// auto exposure off (1 or 0)
    ParamAddValue(param, catname, "CamAec2", 1, false, "true");          	// automatic exposure sensor  (0 or 1)
    ParamAddValue(param, catname, "CamAeLevel", 1, false, "2");       	// auto exposure levels (-2 to 2)
    ParamAddValue(param, catname, "CamAecValue", 1, false, "600");      	// set exposure manually  (0-1200)
    ParamAddValue(param, catname, "CamAgc", 1, false, "true");           	// auto gain off (1 or 0)
    ParamAddValue(param, catname, "CamAgcGain", 1, false, "8");       	// set gain manually (0 - 30)
    ParamAddValue(param, catname, "CamBpc", 1, false, "true");           	// black pixel correction
    ParamAddValue(param, catname, "CamWpc", 1, false, "true");           	// white pixel correction
    ParamAddValue(param, catname, "CamRawGma", 1, false, "true");        	// (1 or 0)
    ParamAddValue(param, catname, "CamLenc", 1, false, "true");          	// lens correction (1 or 0)
    ParamAddValue(param, catname, "CamHmirror", 1, false, "false");       	// (0 or 1) flip horizontally
    ParamAddValue(param, catname, "CamVflip", 1, false, "false");         	// Invert image (0 or 1)
    ParamAddValue(param, catname, "CamDcw", 1, false, "true");           	// downsize enable (1 or 0)
    ParamAddValue(param, catname, "CamDenoise", 1, false, "0");        // The OV2640 does not support it, OV3660 and OV5640 (0 to 8)
    ParamAddValue(param, catname, "CamZoom", 1, false, "false");
    ParamAddValue(param, catname, "CamZoomOffsetX", 1, false, "0");
    ParamAddValue(param, catname, "CamZoomOffsetY", 1, false, "0");
    ParamAddValue(param, catname, "CamZoomSize", 1, false, "0");
    ParamAddValue(param, catname, "LEDIntensity", 1, false, "50");
    ParamAddValue(param, catname, "Demo");

    var catname = "Alignment";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "InitialRotate", 1, false, "false");
    ParamAddValue(param, catname, "SearchFieldX");
    ParamAddValue(param, catname, "SearchFieldY");
    ParamAddValue(param, catname, "AlignmentAlgo");

    var catname = "Digits";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "Model");
    ParamAddValue(param, catname, "CNNGoodThreshold", 1);
    ParamAddValue(param, catname, "ROIImagesLocation");
    ParamAddValue(param, catname, "ROIImagesRetention");

    var catname = "Analog";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "Model");
    ParamAddValue(param, catname, "ROIImagesLocation");
    ParamAddValue(param, catname, "ROIImagesRetention");

    var catname = "PostProcessing";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    // These controls are optional in the UI and must not become checked just
    // because a schema default exists.
    ParamAddValue(param, catname, "DecimalShift", 1, true, "0", null, false);
    ParamAddValue(param, catname, "AnalogToDigitTransitionStart", 1, true, "9.2", null, false);
    ParamAddValue(param, catname, "ContinuousLastDigit", 1, true, "false");
    ParamAddValue(param, catname, "ChangeRateThreshold", 1, true, "2", null, false);
    // ParamAddValue(param, catname, "PreValueUse", 1, true, "true");
    ParamAddValue(param, catname, "PreValueUse");
    ParamAddValue(param, catname, "PreValueAgeStartup");
    ParamAddValue(param, catname, "AllowNegativeRates", 1, true, "false");
    ParamAddValue(param, catname, "MaxRateValue", 1, true, "0.05", null, false);
    ParamAddValue(param, catname, "MaxRateType", 1, true);
    ParamAddValue(param, catname, "ExtendedResolution", 1, true, "false");
    ParamAddValue(param, catname, "IgnoreLeadingNaN", 1, true, "false");
    // ParamAddValue(param, catname, "IgnoreAllNaN", 1, true, "false");
    ParamAddValue(param, catname, "ErrorMessage");
    ParamAddValue(param, catname, "CheckDigitIncreaseConsistency", 1, true, "false");

    var catname = "MQTT";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "Uri");
    ParamAddValue(param, catname, "MainTopic", 1, false);
    ParamAddValue(param, catname, "ClientID");
    ParamAddValue(param, catname, "user");
    ParamAddValue(param, catname, "password");
    ParamAddValue(param, catname, "RetainMessages");
    ParamAddValue(param, catname, "DomoticzTopicIn");
    ParamAddValue(param, catname, "DomoticzIDX", 1, true);
    ParamAddValue(param, catname, "HomeassistantDiscovery");
    ParamAddValue(param, catname, "MeterType");
    ParamAddValue(param, catname, "CACert");
    ParamAddValue(param, catname, "ClientCert");
    ParamAddValue(param, catname, "ClientKey");
    ParamAddValue(param, catname, "ValidateServerCert");

    var catname = "InfluxDB";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "Uri");
    ParamAddValue(param, catname, "Database");
//     ParamAddValue(param, catname, "Measurement");
    ParamAddValue(param, catname, "user");
    ParamAddValue(param, catname, "password");
    ParamAddValue(param, catname, "Measurement", 1, true);
    ParamAddValue(param, catname, "Field", 1, true);

    var catname = "InfluxDBv2";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "Uri");
    ParamAddValue(param, catname, "Bucket");
//     ParamAddValue(param, catname, "Measurement");
    ParamAddValue(param, catname, "Org");
    ParamAddValue(param, catname, "Token");
    ParamAddValue(param, catname, "Measurement", 1, true);
    ParamAddValue(param, catname, "Field", 1, true);

    var catname = "Webhook";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "Uri");
    ParamAddValue(param, catname, "ApiKey");
    ParamAddValue(param, catname, "UploadImg");

    var catname = "GPIO";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    // Register the complete GPIO number range supported by the ESP32 family.
    // The active board profile controls which entries get UI controls and may be enabled.
    for (var gpioNumber = 0; gpioNumber <= 48; ++gpioNumber) {
        ParamAddValue(param, catname, "IO" + gpioNumber, 6, false, "",
            [null, null, /^[0-9]*$/, null, null, /^[a-zA-Z0-9_-]*$/]);
    }
    ParamAddValue(param, catname, "LEDType");
    ParamAddValue(param, catname, "LEDNumbers");
    ParamAddValue(param, catname, "LEDColor", 3);
     // Default Values, um abwärtskompatiblität zu gewährleisten
    param[catname]["LEDType"]["value1"] = "WS2812";
    param[catname]["LEDNumbers"]["value1"] = "2";
    param[catname]["LEDColor"]["value1"] = "50";
    param[catname]["LEDColor"]["value2"] = "50";
    param[catname]["LEDColor"]["value3"] = "50";

    var catname = "AutoTimer";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    //ParamAddValue(param, catname, "AutoStart");
    ParamAddValue(param, catname, "Interval");     

    var catname = "DataLogging";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "DataLogActive");
    ParamAddValue(param, catname, "DataFilesRetention");     

    var catname = "Debug";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "LogLevel");
    ParamAddValue(param, catname, "LogfilesRetention");

    var catname = "System";
    category[catname] = new Object();
    category[catname]["enabled"] = false;
    category[catname]["found"] = false;
    param[catname] = new Object();
    ParamAddValue(param, catname, "Tooltip", 1, false, "true");	
    ParamAddValue(param, catname, "TimeZone");
    ParamAddValue(param, catname, "TimeServer");         
    ParamAddValue(param, catname, "Hostname");   
    ParamAddValue(param, catname, "RSSIThreshold");   
    ParamAddValue(param, catname, "CPUFrequency");
    ParamAddValue(param, catname, "SetupMode"); 
     
    while (aktline < config_split.length){
        for (var cat in category) {
            zw = cat.toUpperCase();
            zw1 = "[" + zw + "]";
            zw2 = ";[" + zw + "]";
            
            if ((config_split[aktline].trim().toUpperCase() == zw1) || (config_split[aktline].trim().toUpperCase() == zw2)) {
                if (config_split[aktline].trim().toUpperCase() == zw1) {
                    category[cat]["enabled"] = true;
                }
                
                category[cat]["found"] = true;
                category[cat]["line"] = aktline;
                aktline = ParseConfigParamAll(aktline, cat);
                continue;
            }
        }
        
        aktline++;
    }

    // Make the downward compatiblity with DataLogging
    if (category["DataLogging"]["found"] == false) {
        category["DataLogging"]["found"] = true;
        category["DataLogging"]["enabled"] = true;

        param["DataLogging"]["DataLogActive"]["found"] = true;
        param["DataLogging"]["DataLogActive"]["enabled"] = true;
        param["DataLogging"]["DataLogActive"]["value1"] = "true";
          
        param["DataLogging"]["DataFilesRetention"]["found"] = true;
        param["DataLogging"]["DataFilesRetention"]["enabled"] = true;
        param["DataLogging"]["DataFilesRetention"]["value1"] = "3";
    }

    if (category["DataLogging"]["enabled"] == false) {
        category["DataLogging"]["enabled"] = true
    }

    if (param["DataLogging"]["DataLogActive"]["enabled"] == false && param["DataLogging"]["DataLogActive"]["value1"] == "") {
        param["DataLogging"]["DataLogActive"]["found"] = true;
        param["DataLogging"]["DataLogActive"]["enabled"] = true;
        param["DataLogging"]["DataLogActive"]["value1"] = "true";
    }

    if (param["DataLogging"]["DataFilesRetention"]["enabled"] == false && param["DataLogging"]["DataFilesRetention"]["value1"] == "") {
        param["DataLogging"]["DataFilesRetention"]["found"] = true;
        param["DataLogging"]["DataFilesRetention"]["enabled"] = true;
        param["DataLogging"]["DataFilesRetention"]["value1"] = "3";
    }

    // Downward compatibility: Create RSSIThreshold if not available
    if (param["System"]["RSSIThreshold"]["found"] == false) {
        param["System"]["RSSIThreshold"]["found"] = true;
        param["System"]["RSSIThreshold"]["enabled"] = false;
        param["System"]["RSSIThreshold"]["value1"] = "0";
    }

    // Apply defaults only to parameters that are absent from config.ini.
    // Explicitly commented-out settings must stay disabled.
    ApplyDeclaredParameterDefaults();
}

function GetParameterDefaultValue(_definition, _index) {
    var _defaultValue = _definition["defaultValue"];

    if (Array.isArray(_defaultValue)) {
        _defaultValue = _defaultValue[_index];
    }

    if (_defaultValue === null || typeof _defaultValue === "undefined" || _defaultValue === "") {
        return null;
    }

    return _defaultValue;
}

function HasParameterDefault(_definition) {
    for (var j = 0; j < _definition["anzParam"]; ++j) {
        if (GetParameterDefaultValue(_definition, j) !== null) {
            return true;
        }
    }

    return false;
}

function ApplyDeclaredParameterDefaults() {
    for (var defaultCategory in param) {
        for (var defaultName in param[defaultCategory]) {
            var definition = param[defaultCategory][defaultName];
            if (!HasParameterDefault(definition)) {
                continue;
            }

            if (definition["Numbers"] === true) {
                // A config.ini "default.Parameter" line overrides schema defaults
                // for meters that do not have their own explicit entry.
                var sharedDefaultParameter = null;
                for (var defaultNumber = 0; defaultNumber < NUMBERS.length; ++defaultNumber) {
                    if (NUMBERS[defaultNumber]["name"] === "default") {
                        var sharedCategory = NUMBERS[defaultNumber][defaultCategory];
                        sharedDefaultParameter = sharedCategory ? sharedCategory[defaultName] : null;
                        break;
                    }
                }

                for (var numberIndex = 0; numberIndex < NUMBERS.length; ++numberIndex) {
                    var numberCategory = NUMBERS[numberIndex][defaultCategory];
                    var numberParameter = numberCategory ? numberCategory[defaultName] : null;
                    if (!numberParameter || numberParameter["found"]) {
                        continue;
                    }

                    if (sharedDefaultParameter && sharedDefaultParameter["found"]) {
                        numberParameter["enabled"] = sharedDefaultParameter["enabled"];
                        for (var valueIndex = 1; valueIndex <= definition["anzParam"]; ++valueIndex) {
                            var sharedValue = sharedDefaultParameter["value" + valueIndex];
                            if (typeof sharedValue !== "undefined") {
                                numberParameter["value" + valueIndex] = sharedValue;
                            }
                        }
                    } else {
                        numberParameter["enabled"] = definition["defaultEnabled"];
                    }

                    numberParameter["found"] = true;
                }
            } else if (!definition["found"]) {
                definition["found"] = true;
                definition["enabled"] = definition["defaultEnabled"];
            }
        }
    }
}

function ParamAddValue(param, _cat, _param, _anzParam = 1, _isNUMBER = false, _defaultValue = "", _checkRegExList = null, _defaultEnabled = true) {
    param[_cat][_param] = new Object();
    param[_cat][_param]["found"] = false;
    param[_cat][_param]["enabled"] = false;
    param[_cat][_param]["line"] = -1;
    param[_cat][_param]["anzParam"] = _anzParam;
    param[_cat][_param]["defaultValue"] = _defaultValue;
    param[_cat][_param]["defaultEnabled"] = _defaultEnabled;
    param[_cat][_param]["Numbers"] = _isNUMBER;
    param[_cat][_param].checkRegExList = _checkRegExList;

    // Seed only declared defaults. Arrays support a different default per value slot.
    for (var j = 1; j <= _anzParam; ++j) {
        var defaultValue = GetParameterDefaultValue(param[_cat][_param], j - 1);
        if (defaultValue !== null) {
            param[_cat][_param]["value" + j] = defaultValue;
        }
    }
};

function ParseConfigParamAll(_aktline, _catname) {
    ++_aktline;

    while ((_aktline < config_split.length) && !(config_split[_aktline][0] == "[") && !((config_split[_aktline][0] == ";") && (config_split[_aktline][1] == "["))) {
        var _input = config_split[_aktline];
        let [isCom, input] = isCommented(_input);
        var linesplit = ZerlegeZeile(input);
        ParamExtractValueAll(param, linesplit, _catname, _aktline, isCom);
        
        if (!isCom && (linesplit.length >= 5) && (_catname == 'Digits')) {
            ExtractROIs(input, "digit");
        }
        
        if (!isCom && (linesplit.length >= 5) && (_catname == 'Analog')) {
            ExtractROIs(input, "analog");
        }
        
        if (!isCom && (linesplit.length == 3) && (_catname == 'Alignment')) {
            _newref = new Object();
            _newref["name"] = linesplit[0];
            _newref["x"] = linesplit[1];
            _newref["y"] = linesplit[2];
            REFERENCES.push(_newref);
        }

        ++_aktline;
    }
	
    return _aktline; 
}

function ParamExtractValue(_param, _linesplit, _catname, _paramname, _aktline, _iscom, _anzvalue = 1) {
    if ((_linesplit[0].toUpperCase() == _paramname.toUpperCase()) && (_linesplit.length > _anzvalue)) {
        _param[_catname][_paramname]["found"] = true;
        _param[_catname][_paramname]["enabled"] = !_iscom;
        _param[_catname][_paramname]["line"] = _aktline;
        _param[_catname][_paramname]["anzpara"] = _anzvalue;
        
        for (var j = 1; j <= _anzvalue; ++j) {
            _param[_catname][_paramname]["value"+j] = _linesplit[j];
        }
    }
}

function ParamExtractValueAll(_param, _linesplit, _catname, _aktline, _iscom) {
    for (var paramname in _param[_catname]) {
        _AktROI = "default";
        _AktPara = _linesplit[0];
        _pospunkt = _AktPara.indexOf (".");
        
        if (_pospunkt > -1) {
            _AktROI = _AktPara.substring(0, _pospunkt);
            _AktPara = _AktPara.substring(_pospunkt+1);
        }
        
        if (_AktPara.toUpperCase() == paramname.toUpperCase()) {
            var definition = _param[_catname][paramname];
            while (_linesplit.length <= definition["anzParam"]) {
                var nextValueIndex = _linesplit.length - 1;
                var nextDefaultValue = GetParameterDefaultValue(definition, nextValueIndex);
                _linesplit.push(nextDefaultValue === null ? "" : nextDefaultValue);
            }

            // Fill empty interior slots as well as missing trailing values.
            for (var defaultIndex = 1; defaultIndex <= definition["anzParam"]; ++defaultIndex) {
                var fieldDefault = GetParameterDefaultValue(definition, defaultIndex - 1);
                if ((_linesplit[defaultIndex] === "" || typeof _linesplit[defaultIndex] === "undefined") &&
                    fieldDefault !== null) {
                    _linesplit[defaultIndex] = fieldDefault;
                }
            }

            _param[_catname][paramname]["found"] = true;
            _param[_catname][paramname]["enabled"] = !_iscom;
            _param[_catname][paramname]["line"] = _aktline;
            
            if (_param[_catname][paramname]["Numbers"] == true) {        // möglicher Multiusage
                abc = getNUMBERS(_linesplit[0]);
                abc[_catname][paramname] = new Object;
                abc[_catname][paramname]["found"] = true;
                abc[_catname][paramname]["enabled"] = !_iscom;
     
                for (var j = 1; j <= _param[_catname][paramname]["anzParam"]; ++j) {
                    abc[_catname][paramname]["value"+j] = _linesplit[j];
                }
				
                if (abc["name"] == "default") {
                    for (_num in NUMBERS) {        // wert mit Default belegen
                        if (NUMBERS[_num][_catname][paramname]["found"] == false) {
                            NUMBERS[_num][_catname][paramname]["found"] = true;
                            NUMBERS[_num][_catname][paramname]["enabled"] = !_iscom;
                            NUMBERS[_num][_catname][paramname]["line"] = _aktline;
                                
                            for (var j = 1; j <= _param[_catname][paramname]["anzParam"]; ++j) {
                                NUMBERS[_num][_catname][paramname]["value"+j] = _linesplit[j];
                            }
                        }
                    }
                }
            }
            else {
                _param[_catname][paramname]["found"] = true;
                _param[_catname][paramname]["enabled"] = !_iscom;
                _param[_catname][paramname]["line"] = _aktline;
                    
                for (var j = 1; j <= _param[_catname][paramname]["anzParam"]; ++j) {
                    _param[_catname][paramname]["value"+j] = _linesplit[j];
                }
            }
        }
    }
}

function getConfigParameters() {
    return param;
}

function WriteConfigININew() {
    // Cleanup empty NUMBERS
    for (var j = 0; j < NUMBERS.length; ++j) {
        if ((NUMBERS[j]["digit"].length + NUMBERS[j]["analog"].length) == 0) {
            NUMBERS.splice(j, 1);
        }
    }

    config_split = new Array(0);

    for (var cat in param) {
        text = "[" + cat + "]";
		  
        if (!category[cat]["enabled"]) {
            text = ";" + text;
        }
        
        config_split.push(text);

        for (var name in param[cat]) {
            // Do not write synthetic or board-forbidden GPIO entries.
            if (cat === "GPIO" && name.indexOf("IO") === 0 &&
                (!window.GPIO_AVAILABLE_PINS ||
                 window.GPIO_AVAILABLE_PINS.indexOf(parseInt(name.substring(2), 10)) === -1)) {
                continue;
            }

            if (param[cat][name]["Numbers"]) {
                for (_num in NUMBERS) {
                    text = NUMBERS[_num]["name"] + "." + name;

                    var text = text + " =" 
                         
                    for (var j = 1; j <= param[cat][name]["anzParam"]; ++j) {
                        if (!(typeof NUMBERS[_num][cat][name]["value"+j] == 'undefined')) {
                            text = text + " " + NUMBERS[_num][cat][name]["value"+j];
                        }
                    }
						 
                    if (!NUMBERS[_num][cat][name]["enabled"]) {
                        text = ";" + text;
                    }
						 
                    config_split.push(text);
                }
            }
            else {
                var text = name + " =" 
                    
                for (var j = 1; j <= param[cat][name]["anzParam"]; ++j) {
                    if (!(typeof param[cat][name]["value"+j] == 'undefined')) {
                        text = text + " " + param[cat][name]["value"+j];
                    }
                }
					
                if (!param[cat][name]["enabled"]) {
                    text = ";" + text;
                }
					
                config_split.push(text);
            }
        }
		  
        if (cat == "Digits") {
            for (var _roi in NUMBERS) {
                if (NUMBERS[_roi]["digit"].length > 0) {
                    for (var _roiddet in NUMBERS[_roi]["digit"]) {
                        text = NUMBERS[_roi]["name"] + "." + NUMBERS[_roi]["digit"][_roiddet]["name"];
                        text = text + " " + NUMBERS[_roi]["digit"][_roiddet]["x"];
                        text = text + " " + NUMBERS[_roi]["digit"][_roiddet]["y"];
                        text = text + " " + NUMBERS[_roi]["digit"][_roiddet]["dx"];
                        text = text + " " + NUMBERS[_roi]["digit"][_roiddet]["dy"];
                        text = text + " " + NUMBERS[_roi]["digit"][_roiddet]["CCW"];
                        config_split.push(text);
                    }
                }
            }
        }
		  
        if (cat == "Analog") {
            for (var _roi in NUMBERS) {
                if (NUMBERS[_roi]["analog"].length > 0) {
                    for (var _roiddet in NUMBERS[_roi]["analog"]) {
                        text = NUMBERS[_roi]["name"] + "." + NUMBERS[_roi]["analog"][_roiddet]["name"];
                        text = text + " " + NUMBERS[_roi]["analog"][_roiddet]["x"];
                        text = text + " " + NUMBERS[_roi]["analog"][_roiddet]["y"];
                        text = text + " " + NUMBERS[_roi]["analog"][_roiddet]["dx"];
                        text = text + " " + NUMBERS[_roi]["analog"][_roiddet]["dy"];
                        text = text + " " + NUMBERS[_roi]["analog"][_roiddet]["CCW"];
                        config_split.push(text);
                    }
                }
            }
        }
		  
        if (cat == "Alignment") {
            for (var _roi in REFERENCES) {
                text = REFERENCES[_roi]["name"];
                text = text + " " + REFERENCES[_roi]["x"];
                text = text + " " + REFERENCES[_roi]["y"];
                config_split.push(text);
            }
        }

        config_split.push("");
    }
}

function isCommented(input) {
    let isComment = false;
		  
    if (input.charAt(0) == ';') {
        isComment = true;
        input = input.substr(1, input.length-1);
    }
		  
    return [isComment, input];
}    

function SaveConfigToServer(_domainname){
    // leere Zeilen am Ende löschen
    var zw = config_split.length - 1;
	 
    while (config_split[zw] == "") {
        config_split.pop();
    }

    var config_gesamt = "";
	 
    for (var i = 0; i < config_split.length; ++i)
    {
        config_gesamt = config_gesamt + config_split[i] + "\n";
    } 

    FileDeleteOnServer("/config/config.ini", _domainname);
    FileSendContent(config_gesamt, "/config/config.ini", _domainname);          
}

function getConfig() {
    return config_gesamt;
}

function getConfigCategory() {
    return category;
}

function ExtractROIs(_aktline, _type){
    var linesplit = ZerlegeZeile(_aktline);
    abc = getNUMBERS(linesplit[0], _type);
    abc["pos_ref"] = _aktline;
    abc["x"] = linesplit[1];
    abc["y"] = linesplit[2];
    abc["dx"] = linesplit[3];
    abc["dy"] = linesplit[4];
    abc["ar"] = parseFloat(linesplit[3]) / parseFloat(linesplit[4]);
    abc["CCW"] = "false";
    
    if (linesplit.length >= 6) {
        abc["CCW"] = linesplit[5];
	}
}

function getNUMBERS(_name, _type, _create = true) {
    _pospunkt = _name.indexOf (".");
    
    if (_pospunkt > -1) {
        _digit = _name.substring(0, _pospunkt);
        _roi = _name.substring(_pospunkt+1);
    }
    else {
        _digit = "default";
        _roi = _name;
    }

    _ret = -1;

    for (i = 0; i < NUMBERS.length; ++i) {
        if (NUMBERS[i]["name"] == _digit) {
            _ret = NUMBERS[i];
        }
    }

    if (!_create) {         // nicht gefunden und soll auch nicht erzeugt werden, ggf. geht eine NULL zurück
          return _ret;
    }

    if (_ret == -1) {
        _ret = new Object();
        _ret["name"] = _digit;
        _ret['digit'] = new Array();
        _ret['analog'] = new Array();

        for (_cat in param) {
            for (_param in param[_cat]) {
                if (param[_cat][_param]["Numbers"] == true){
                    if (typeof  _ret[_cat] == 'undefined') {
                        _ret[_cat] = new Object();
                    }
					
                    _ret[_cat][_param] = new Object();
                    _ret[_cat][_param]["found"] = false;
                    _ret[_cat][_param]["enabled"] = false;
                    _ret[_cat][_param]["anzParam"] = param[_cat][_param]["anzParam"];

                    // Meter records may be created after the config's shared
                    // "default.Parameter" line, so seed them from schema defaults.
                    for (var defaultIndex = 1; defaultIndex <= param[_cat][_param]["anzParam"]; ++defaultIndex) {
                        var defaultValue = GetParameterDefaultValue(param[_cat][_param], defaultIndex - 1);
                        if (defaultValue !== null) {
                            _ret[_cat][_param]["value" + defaultIndex] = defaultValue;
                        }
                    } 
                }
            }
        }

        NUMBERS.push(_ret);
    }

    if (typeof _type == 'undefined') {            // muss schon existieren !!! - also erst nach Digits / Analog aufrufen
        return _ret;
    }

    neuroi = new Object();
    neuroi["name"] = _roi;
    _ret[_type].push(neuroi);

    return neuroi;
}

function CopyReferenceToImgTmp(_domainname) {
    for (index = 0; index < 2; ++index) {
        _filenamevon = REFERENCES[index]["name"];
        _filenamenach = _filenamevon.replace("/config/", "/img_tmp/");
        FileDeleteOnServer(_filenamenach, _domainname);
        FileCopyOnServer(_filenamevon, _filenamenach, _domainname);
     
        _filenamevon = _filenamevon.replace(".jpg", "_org.jpg");
        _filenamenach = _filenamenach.replace(".jpg", "_org.jpg");
        FileDeleteOnServer(_filenamenach, _domainname);
        FileCopyOnServer(_filenamevon, _filenamenach, _domainname);
    }
}

function GetReferencesInfo(){
    return REFERENCES;
}

function UpdateConfigReferences(_domainname){
    for (var index = 0; index < 2; ++index) {
        _filenamenach = REFERENCES[index]["name"];
        _filenamevon = _filenamenach.replace("/config/", "/img_tmp/");
        FileDeleteOnServer(_filenamenach, _domainname);
        FileCopyOnServer(_filenamevon, _filenamenach, _domainname);
     
        _filenamenach = _filenamenach.replace(".jpg", "_org.jpg");
        _filenamevon = _filenamevon.replace(".jpg", "_org.jpg");
        FileDeleteOnServer(_filenamenach, _domainname);
        FileCopyOnServer(_filenamevon, _filenamenach, _domainname);
    }
}

function UpdateConfigReference(_anzneueref, _domainname){
    var index = 0;

    if (_anzneueref == 1) {	
        index = 0;
    }

    else if (_anzneueref == 2) {
        index = 1;
    }

    _filenamenach = REFERENCES[index]["name"];
    _filenamevon = _filenamenach.replace("/config/", "/img_tmp/");

    FileDeleteOnServer(_filenamenach, _domainname);
    FileCopyOnServer(_filenamevon, _filenamenach, _domainname);

    _filenamenach = _filenamenach.replace(".jpg", "_org.jpg");
    _filenamevon = _filenamevon.replace(".jpg", "_org.jpg");

    FileDeleteOnServer(_filenamenach, _domainname);
    FileCopyOnServer(_filenamevon, _filenamenach, _domainname);
}	

function getNUMBERInfo(){
     return NUMBERS;
}

function RenameNUMBER(_alt, _neu){
    if ((_neu.indexOf(".") >= 0) || (_neu.indexOf(",") >= 0) || (_neu.indexOf(" ") >= 0) || (_neu.indexOf("\"") >= 0)) {
        return "Number sequence name must not contain , . \" or a space";
    }

    index = -1;
    found = false;
    
	for (i = 0; i < NUMBERS.length; ++i) {
        if (NUMBERS[i]["name"] == _alt) {
            index = i;
        }
		
        if (NUMBERS[i]["name"] == _neu) {
            found = true;
        }
    }

    if (found) {
        return "Number sequence name is already existing, please choose another name";
    }

    NUMBERS[index]["name"] = _neu;
     
    return "";
}

function DeleteNUMBER(_delete){
    if (NUMBERS.length == 1) {
        return "One number sequence is mandatory. Therefore this cannot be deleted"
    }
     
    index = -1;
	 
    for (i = 0; i < NUMBERS.length; ++i) {
        if (NUMBERS[i]["name"] == _delete) {
            index = i;
        }
    }

    if (index > -1) {
        NUMBERS.splice(index, 1);
    }

    return "";
}

function CreateNUMBER(_numbernew){
    found = false;
    
    for (i = 0; i < NUMBERS.length; ++i) {
        if (NUMBERS[i]["name"] == _numbernew) {
            found = true;
        }
    }

    if (found) {
        return "Number sequence name is already existing, please choose another name";
    }

    _ret = new Object();
    _ret["name"] = _numbernew;
    _ret['digit'] = new Array();
    _ret['analog'] = new Array();

    for (_cat in param) {
        for (_param in param[_cat]) {
            if (param[_cat][_param]["Numbers"] == true) {
                if (typeof (_ret[_cat]) === "undefined") {
                    _ret[_cat] = new Object();
                }
					
                _ret[_cat][_param] = new Object();
					
                if (param[_cat][_param]["defaultValue"] === "") {
                    _ret[_cat][_param]["found"] = false;
                    _ret[_cat][_param]["enabled"] = false;
                }
                else {
                    _ret[_cat][_param]["found"] = true;
                    _ret[_cat][_param]["enabled"] = true;
                    _ret[_cat][_param]["value1"] = param[_cat][_param]["defaultValue"];

                }
					
                _ret[_cat][_param]["anzParam"] = param[_cat][_param]["anzParam"]; 
            }
        }
    }

    NUMBERS.push(_ret);               
    return "";
}

function getROIInfo(_typeROI, _number){
    index = -1;
    
    for (var i = 0; i < NUMBERS.length; ++i) {
        if (NUMBERS[i]["name"] == _number) {
            index = i;
        }
    }

    if (index != -1) {
        return NUMBERS[index][_typeROI];
    }
    else {
        return "";
    }
}

function RenameROI(_number, _type, _alt, _neu){
    if ((_neu.includes("=")) || (_neu.includes(".")) || (_neu.includes(":")) || (_neu.includes(",")) || (_neu.includes(";")) || (_neu.includes(" ")) || (_neu.includes("\""))) {
        return "ROI name must not contain . : , ; = \" or space";
    }

    index = -1;
    found = false;
    _indexnumber = -1;
    
    for (j = 0; j < NUMBERS.length; ++j) {
        if (NUMBERS[j]["name"] == _number) {
            _indexnumber = j;
        }
    }

    if (_indexnumber == -1) {
        return "Number sequence not existing. ROI cannot be renamed"
    }

    for (i = 0; i < NUMBERS[_indexnumber][_type].length; ++i) {
        if (NUMBERS[_indexnumber][_type][i]["name"] == _alt) {
            index = i;
        }
		
        if (NUMBERS[_indexnumber][_type][i]["name"] == _neu) {
            found = true;
        }
    }

    if (found) {
        return "ROI name is already existing, please choose another name";
    }

    NUMBERS[_indexnumber][_type][index]["name"] = _neu;
     
    return "";
}

function DeleteNUMBER(_delte) {
    if (NUMBERS.length == 1) {
        return "The last number cannot be deleted"
    }
	
    index = -1;
    
    for (i = 0; i < NUMBERS.length; ++i) {
        if (NUMBERS[i]["name"] == _delte) {
            index = i;
        }
    }

    if (index > -1) {
        NUMBERS.splice(index, 1);
    }

    return "";
}

function CreateROI(_number, _type, _pos, _roinew, _x, _y, _dx, _dy, _CCW){
    _indexnumber = -1;
    
    for (j = 0; j < NUMBERS.length; ++j) {
        if (NUMBERS[j]["name"] == _number) {
            _indexnumber = j;
        }
    }

    if (_indexnumber == -1) {
        return "Number sequence not existing. ROI cannot be created"
    }

    found = false;
    
    for (i = 0; i < NUMBERS[_indexnumber][_type].length; ++i) {
        if (NUMBERS[_indexnumber][_type][i]["name"] == _roinew) {
            found = true;
        }
    }

    if (found) {
        return "ROI name is already existing, please choose another name";
    }

    _ret = new Object();
    _ret["name"] = _roinew;
    _ret["x"] = _x;
    _ret["y"] = _y;
    _ret["dx"] = _dx;
    _ret["dy"] = _dy;
    _ret["ar"] = _dx / _dy;
    _ret["CCW"] = _CCW;

    NUMBERS[_indexnumber][_type].splice(_pos+1, 0, _ret);

    return "";
}
