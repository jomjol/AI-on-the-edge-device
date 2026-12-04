async function SaveConfigToServer(_domainname) {
    while (config_split.length > 0 && config_split[config_split.length - 1] === "") {
        config_split.pop();
    }

    config_gesamt = config_split.join("\n") + "\n";
    await FileDeleteOnServer("/config/config.ini", _domainname);
    return await FileSendContent(config_gesamt, "/config/config.ini", _domainname);
}

async function UpdateConfig(zw, _index, _enhance, _domainname) {
    var namezw = zw["name"];
    await FileCopyOnServer("/img_tmp/ref_zw.jpg", namezw, _domainname);

    namezw = zw["name"].replace(".jpg", "_org.jpg");
    await FileCopyOnServer("/img_tmp/ref_zw_org.jpg", namezw, _domainname);
}

function createReader(file) {
     var image = new Image();
	 
     reader.onload = function(evt) {
         var image = new Image();
		 
         image.onload = function(evt) {
             var width = this.width;
             var height = this.height;
         };
		 
         image.src = evt.target.result; 
     };
	 
     reader.readAsDataURL(file);
 }


function ZerlegeZeile(input, delimiter = " =\t\r") {
    var Output = Array(0);
//          delimiter = " =,\t";
     
    /* The input can have multiple formats: 
     *  - key = value
     *  - key = value1 value2 value3 ...
     *  - key value1 value2 value3 ...
     *  
     * Examples:
     *  - ImageSize = VGA
     *  - IO0 = input disabled 10 false false 
     *  - main.dig1 28 144 55 100 false
     * 
     * This causes issues eg. if a password key has a whitespace or equal sign in its value.
     * As a workaround and to not break any legacy usage, we enforce to only use the
     * equal sign, if the key is "password"
     */
    if (input.includes("password") || input.includes("Token")) { // Line contains a password, use the equal sign as the only delimiter and only split on first occurrence
        var pos = input.indexOf("=");
        delimiter = " \t\r"
        Output.push(trim(input.substr(0, pos), delimiter));
        Output.push(trim(input.substr(pos +1, input.length), delimiter));
    }
    else { // Legacy Mode
        input = trim(input, delimiter);
        var pos = findDelimiterPos(input, delimiter);
        var token;
        
		while (pos > -1) {
            token = input.substr(0, pos);
            token = trim(token, delimiter);
            Output.push(token);
            input = input.substr(pos+1, input.length);
            input = trim(input, delimiter);
            pos = findDelimiterPos(input, delimiter);
        }
        
		Output.push(input);
    }
     
    return Output;
}    


function findDelimiterPos(input, delimiter) {
    var pos = -1;
    var zw;
    var akt_del;
     
    for (var anz = 0; anz < delimiter.length; ++anz) {
        akt_del = delimiter[anz];
        zw = input.indexOf(akt_del);
        
		if (zw > -1) {
            if (pos > -1) {
                if (zw < pos) {
                    pos = zw;
				}
            }
            else {
                pos = zw;
			}
        }
    }
    
	return pos;
}
     

function trim(istring, adddelimiter) {
    while ((istring.length > 0) && (adddelimiter.indexOf(istring[0]) >= 0)) {
        istring = istring.substr(1, istring.length-1);
    }
          
    while ((istring.length > 0) && (adddelimiter.indexOf(istring[istring.length-1]) >= 0)) {
        istring = istring.substr(0, istring.length-1);
    }

    return istring;
}
     

function getConfig() {
    return config_gesamt;
}

     
async function loadConfig(_domainname) {
    try {
        const response = await fetch(_domainname + "/fileserver/config/config.ini");
        if (!response.ok) {
            console.warn("Could not load configuration:", response.status, response.statusText);
            return false;
        }

        config_gesamt = (await response.text()).replace("InitalRotate", "InitialRotate");
        return true;
    } catch (error) {
        console.warn("Could not load configuration:", error);
        return false;
    }
}

function dataURLtoBlob(dataurl) {
    var arr = dataurl.split(','), mime = arr[0].match(/:(.*?);/)[1],
          bstr = atob(arr[1]), n = bstr.length, u8arr = new Uint8Array(n);
    
	while(n--){
        u8arr[n] = bstr.charCodeAt(n);
    }
    
	return new Blob([u8arr], {type:mime});
}	
 

async function FileCopyOnServer(_source, _target, _domainname = "") {
    try {
        const url = _domainname + "/editflow?task=copy&in=" + _source + "&out=" + _target;
        const response = await fetch(url);
        if (!response.ok) {
            console.warn("File copy failed:", response.status, response.statusText);
        }
        return response.ok;
    } catch (error) {
        console.warn("File copy failed:", error);
        return false;
    }
}

async function FileDeleteOnServer(_filename, _domainname = "") {
    try {
        const response = await fetch(_domainname + "/delete" + _filename, { method: "POST" });
        if (!response.ok) {
            console.warn("File delete failed:", response.status, response.statusText);
        }
        return response.ok;
    } catch (error) {
        console.warn("File delete failed:", error);
        return false;
    }
}

async function FileSendContent(_content, _filename, _domainname = "") {
    try {
        const response = await fetch(_domainname + "/upload" + _filename, {
            method: "POST",
            body: _content
        });
        if (!response.ok) {
            firework.launch("An error occurred while saving the file: " + response.statusText, "danger", 30000);
        }
        return response.ok;
    } catch (error) {
        firework.launch("Failed to send file to device: " + error, "danger", 30000);
        return false;
    }
}

async function MakeRefImageZW(zw, _enhance, _domainname) {
    var _filename = zw["name"].replace("/config/", "/img_tmp/");
    var url = _domainname + "/editflow?task=cutref&in=/config/reference.jpg&out=" + _filename +
        "&x=" + zw["x"] + "&y=" + zw["y"] + "&dx=" + zw["dx"] + "&dy=" + zw["dy"];

    if (_enhance === true) {
        url += "&enhance=true";
    }

    try {
        const response = await fetch(url);
        if (!response.ok) {
            console.warn("Reference image update failed:", response.status, response.statusText);
            return false;
        }

        if ((await response.text()) === "CutImage Done") {
            firework.launch(
                _enhance === true ? "Image Contrast got enhanced" : "Alignment Marker have been updated",
                "success",
                5000
            );
            return true;
        }
    } catch (error) {
        console.warn("Reference image update failed:", error);
    }

    return false;
}

