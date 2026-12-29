/* Offline test of the UPnP client's parsers (src\net\upnpc.c; new code, not part of the game, 2026-11-17): made-up
 * router answers in the shapes the UPnP IGD specification gives (SSDP 200 answers, device descriptions with and
 * without URLBase, absolute / relative control URLs, a PPP-only router, SOAP answers and faults). No network.
 * Build: tools\build_upnptest.bat. */
#include <stdio.h>
#include <string.h>
#include "upnpc.h"

static int s_fail, s_ok;

static void check(int ok, const char *what)
{
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (ok)
        s_ok++;
    else
        s_fail++;
}

int main(void)
{
    char loc[300], out[64], req[2048], host[64], path[256];
    int fault, port;
    UPNPDEV d;
    static const char *ssdp =
        "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=120\r\nST: urn:schemas-upnp-org:service:WANIPConnection:1\r\n"
        "USN: uuid:abc::urn:schemas-upnp-org:service:WANIPConnection:1\r\nEXT:\r\nSERVER: test/1.0 UPnP/1.0\r\n"
        "location: http://192.168.1.1:5000/rootDesc.xml\r\n\r\n";
    static const char *ssdpOther =
        "HTTP/1.1 200 OK\r\nST: urn:dial-multiscreen-org:service:dial:1\r\nLOCATION: http://192.168.1.50:8008/dd.xml\r\n\r\n";
    static const char *descRel =
        "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device><deviceList><device>"
        "<serviceList><service><serviceType>urn:schemas-upnp-org:service:WANCommonInterfaceConfig:1</serviceType>"
        "<controlURL>/ctl/CmnIfCfg</controlURL></service></serviceList><deviceList><device><serviceList><service>"
        "<serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType>"
        "<serviceId>urn:upnp-org:serviceId:WANIPConn1</serviceId><controlURL> /ctl/IPConn </controlURL>"
        "<eventSubURL>/evt/IPConn</eventSubURL></service></serviceList></device></deviceList></device></deviceList>"
        "</device></root>";
    static const char *descBase =
        "<root><URLBase>http://10.0.0.138:49152/</URLBase><device><serviceList><service>"
        "<serviceType>urn:schemas-upnp-org:service:WANPPPConnection:1</serviceType>"
        "<controlURL>upnp/control/WANPPPConn1</controlURL></service></serviceList></device></root>";
    static const char *descAbs =
        "<root><device><serviceList><service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:2</serviceType>"
        "<controlURL>http://192.168.0.1:1780/control?WANIPConnection</controlURL></service></serviceList></device></root>";
    static const char *descNone =
        "<root><device><serviceList><service><serviceType>urn:schemas-upnp-org:service:Layer3Forwarding:1"
        "</serviceType><controlURL>/l3f</controlURL></service></serviceList></device></root>";
    static const char *soapIp =
        "HTTP/1.1 200 OK\r\nContent-Type: text/xml\r\n\r\n<s:Envelope><s:Body><u:GetExternalIPAddressResponse "
        "xmlns:u=\"urn:schemas-upnp-org:service:WANIPConnection:1\"><NewExternalIPAddress>203.0.113.7"
        "</NewExternalIPAddress></u:GetExternalIPAddressResponse></s:Body></s:Envelope>";
    static const char *soapFault =
        "HTTP/1.1 500 Internal Server Error\r\n\r\n<s:Envelope><s:Body><s:Fault><faultcode>s:Client</faultcode>"
        "<faultstring>UPnPError</faultstring><detail><UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\">"
        "<errorCode>718</errorCode><errorDescription>ConflictInMappingEntry</errorDescription></UPnPError></detail>"
        "</s:Fault></s:Body></s:Envelope>";

    check(upnpParseSsdp(ssdp, loc, sizeof(loc)) && !strcmp(loc, "http://192.168.1.1:5000/rootDesc.xml"),
          "SSDP answer: the LOCATION (lower-case header name)");
    check(!upnpParseSsdp(ssdpOther, loc, sizeof(loc)), "SSDP answer of another service: ignored");
    check(upnpParseUrl("http://192.168.1.1:5000/rootDesc.xml", host, sizeof(host), &port, path, sizeof(path)) &&
              !strcmp(host, "192.168.1.1") && port == 5000 && !strcmp(path, "/rootDesc.xml"), "URL with a port");
    check(upnpParseUrl("http://10.0.0.1", host, sizeof(host), &port, path, sizeof(path)) && port == 80 &&
              !strcmp(path, "/"), "URL without port and path");
    memset(&d, 0, sizeof(d));
    check(upnpParseDescription(descRel, "http://192.168.1.1:5000/rootDesc.xml", &d) && !strcmp(d.host, "192.168.1.1") &&
              d.port == 5000 && !strcmp(d.path, "/ctl/IPConn") && strstr(d.service, "WANIPConnection:1"),
          "description: the WANIPConnection's relative controlURL (not the first service's)");
    memset(&d, 0, sizeof(d));
    check(upnpParseDescription(descBase, "http://10.0.0.138:49152/gatedesc.xml", &d) && d.port == 49152 &&
              !strcmp(d.path, "/upnp/control/WANPPPConn1") && strstr(d.service, "WANPPPConnection"),
          "description: URLBase and a PPP-only router");
    memset(&d, 0, sizeof(d));
    check(upnpParseDescription(descAbs, "http://192.168.0.1:80/x.xml", &d) && d.port == 1780 &&
              !strcmp(d.path, "/control?WANIPConnection") && strstr(d.service, "WANIPConnection:2"),
          "description: an absolute controlURL (IGD v2)");
    check(!upnpParseDescription(descNone, "http://192.168.0.1/x.xml", &d), "description without a WAN connection");
    check(upnpParseSoap(soapIp, "NewExternalIPAddress", out, sizeof(out), &fault) && !strcmp(out, "203.0.113.7") &&
              fault == -1, "SOAP: GetExternalIPAddress's answer");
    check(!upnpParseSoap(soapFault, NULL, NULL, 0, &fault) && fault == 718, "SOAP: a fault's errorCode (718)");
    memset(&d, 0, sizeof(d));
    strcpy(d.host, "192.168.1.1"), d.port = 5000, strcpy(d.path, "/ctl/IPConn");
    strcpy(d.service, "urn:schemas-upnp-org:service:WANIPConnection:1");
    {
        int n = upnpBuildSoap(req, sizeof(req), &d, "DeletePortMapping",
                              "<NewRemoteHost></NewRemoteHost><NewExternalPort>2302</NewExternalPort>"
                              "<NewProtocol>UDP</NewProtocol>");
        const char *body = strstr(req, "\r\n\r\n");
        char cl[16];
        snprintf(cl, sizeof(cl), "%d", body ? (int)strlen(body + 4) : -1);
        check(n > 0 && !strncmp(req, "POST /ctl/IPConn HTTP/1.0\r\n", 27) &&
                  strstr(req, "SOAPAction: \"urn:schemas-upnp-org:service:WANIPConnection:1#DeletePortMapping\"") &&
                  strstr(req, "Content-Length: ") && !strncmp(strstr(req, "Content-Length: ") + 16, cl, strlen(cl)),
              "SOAP request: the start line, SOAPAction and the body's length");
    }
    printf("%d ok, %d failed\n", s_ok, s_fail);
    return s_fail ? 1 : 0;
}
